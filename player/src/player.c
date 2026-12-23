/* mpctube-player: loops one converted MP4 on the MPC's screen.
 *
 *   mpctube-player bench FILE              decode as fast as possible, screen untouched
 *   mpctube-player dry   PID SECONDS FILE  play on time, screen untouched
 *   mpctube-player show  PID SECONDS FILE  play on the MPC's screen
 *
 * One thread decodes ahead into a small pool of pictures. The main thread shows each one when it's due, so a slow screen
 * update eats into the pool instead of costing a frame. A frame is dropped only when the next one is already due too.
 *
 * Runs on cores 0-2. On the MPC XL the app keeps MIDI on core 3 and audio on 4-7. */
#define _GNU_SOURCE
#include "display.h"
#include <errno.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define POOL 8
#define SLOW_MS 250.0
#define REPORT_MS 15000.0

static volatile sig_atomic_t stop;
static void on_sig(int s) { (void)s; stop = 1; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void nap(double ms) { if (ms > 0) { struct timespec t = {.tv_sec = (time_t)(ms / 1e3), .tv_nsec = (long)(ms * 1e6) % 1000000000L}; nanosleep(&t, 0); } }
static double cpu_ms(void) { struct rusage r; getrusage(RUSAGE_SELF, &r); return (r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1e3 + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e3; }

/* a small first-in first-out line of pictures */
struct line { struct surface *s[POOL]; int n; };
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static struct line idle, ready;
static int broken; /* the decoder gave up */

static void push(struct line *l, struct surface *s) {
    pthread_mutex_lock(&mu);
    l->s[l->n++] = s;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
}
static struct surface *take(struct line *l) { /* call with mu held */
    struct surface *s = l->s[0];
    memmove(l->s, l->s + 1, --l->n * sizeof *l->s);
    return s;
}

struct film {
    AVFormatContext *fmt;
    AVCodecContext *dec;
    AVPacket *pkt;
    AVFrame *pic;
    int vs;
    double tick, frame_ms, base, last;
    long decoded;
    struct display *d;
};

static int film_open(struct film *f, const char *path, struct display *d) {
    memset(f, 0, sizeof *f);
    f->d = d;
    int e = avformat_open_input(&f->fmt, path, 0, 0);
    if (e < 0) { fprintf(stderr, "can't open %s: %s\n", path, av_err2str(e)); return -1; }
    if ((e = avformat_find_stream_info(f->fmt, 0)) < 0) { fprintf(stderr, "can't read %s: %s\n", path, av_err2str(e)); return -1; }
    const AVCodec *codec = 0;
    f->vs = av_find_best_stream(f->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (f->vs < 0 || !codec) { fprintf(stderr, "no H.264 video in %s\n", path); return -1; }
    AVStream *st = f->fmt->streams[f->vs];
    if (st->codecpar->width != (int)d->w || st->codecpar->height != (int)d->h) {
        fprintf(stderr, "%s is %dx%d and the screen needs %ux%u. Run player/convert.sh on it first\n", path, st->codecpar->width, st->codecpar->height, d->w, d->h);
        return -1;
    }
    f->tick = av_q2d(st->time_base) * 1e3;
    f->frame_ms = st->avg_frame_rate.num ? 1e3 / av_q2d(st->avg_frame_rate) : 1e3 / 30;
    f->dec = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(f->dec, st->codecpar);
    f->dec->thread_count = 3;
    if ((e = avcodec_open2(f->dec, codec, 0)) < 0) { fprintf(stderr, "decoder: %s\n", av_err2str(e)); return -1; }
    f->pkt = av_packet_alloc();
    f->pic = av_frame_alloc();
    return 0;
}

static void copy_picture(struct surface *s, const AVFrame *p, uint32_t w, uint32_t h) {
    for (uint32_t y = 0; y < h; y++) memcpy(s->y + (size_t)y * s->pitch, p->data[0] + (ptrdiff_t)y * p->linesize[0], w);
    for (uint32_t y = 0; y < h / 2; y++) {
        uint8_t *restrict o = s->uv + (size_t)y * s->pitch;
        const uint8_t *restrict u = p->data[1] + (ptrdiff_t)y * p->linesize[1], *restrict v = p->data[2] + (ptrdiff_t)y * p->linesize[2];
        for (uint32_t x = 0; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}

/* hand every finished frame to `sink`; returns 0 to go on, -1 on error, 1 when told to stop */
static int drain(struct film *f, int (*sink)(struct film *)) {
    for (;;) {
        int e = avcodec_receive_frame(f->dec, f->pic);
        if (e == AVERROR(EAGAIN) || e == AVERROR_EOF) return 0;
        if (e < 0) { fprintf(stderr, "decode: %s\n", av_err2str(e)); return -1; }
        if (f->pic->format != AV_PIX_FMT_YUV420P) { fprintf(stderr, "unsupported pixel format. Run player/convert.sh first\n"); return -1; }
        f->last = f->base + (f->pic->best_effort_timestamp - f->fmt->streams[f->vs]->start_time) * f->tick;
        f->decoded++;
        int r = sink(f);
        av_frame_unref(f->pic);
        if (r) return r;
    }
}
static int one_pass(struct film *f, int (*sink)(struct film *)) {
    int e, r;
    long before = f->decoded;
    while ((e = av_read_frame(f->fmt, f->pkt)) >= 0) {
        if (f->pkt->stream_index == f->vs) {
            e = avcodec_send_packet(f->dec, f->pkt);
            av_packet_unref(f->pkt);
            if (e < 0) { fprintf(stderr, "decode: %s\n", av_err2str(e)); return -1; }
            if ((r = drain(f, sink))) return r;
        } else av_packet_unref(f->pkt);
    }
    if (e != AVERROR_EOF) { fprintf(stderr, "read: %s\n", av_err2str(e)); return -1; }
    avcodec_send_packet(f->dec, 0);
    if ((r = drain(f, sink))) return r;
    if (f->decoded == before) { fprintf(stderr, "no frames decoded\n"); return -1; }
    avcodec_flush_buffers(f->dec);
    f->base = f->last + f->frame_ms; /* the next loop follows on without a gap */
    e = avformat_seek_file(f->fmt, f->vs, INT64_MIN, f->fmt->streams[f->vs]->start_time, INT64_MAX, 0);
    if (e < 0) { fprintf(stderr, "rewind: %s\n", av_err2str(e)); return -1; }
    return 0;
}

static int to_pool(struct film *f) {
    pthread_mutex_lock(&mu);
    while (!idle.n && !stop) pthread_cond_wait(&cv, &mu);
    if (stop) { pthread_mutex_unlock(&mu); return 1; }
    struct surface *s = take(&idle);
    pthread_mutex_unlock(&mu);
    copy_picture(s, f->pic, f->d->w, f->d->h);
    s->due = f->last;
    push(&ready, s);
    return 0;
}
static struct surface scrap;
static int to_scrap(struct film *f) { copy_picture(&scrap, f->pic, f->d->w, f->d->h); return stop; }

static void *decode_thread(void *arg) {
    setpriority(PRIO_PROCESS, syscall(SYS_gettid), 10);
    int r;
    while (!(r = one_pass(arg, to_pool)) && !stop) {}
    pthread_mutex_lock(&mu);
    if (r < 0) broken = 1;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
    return 0;
}

struct tally { int shown, dropped, starved, redraws; double upd, updmax, late, latemax, t0, cpu0; };
static void report(struct tally *t, double t1) {
    double el = t1 - t->t0;
    fprintf(stderr, "%.0f s: %d shown, %d dropped, %d waits for the decoder, %.1f fps | update avg %.1f max %.1f ms | on screen after due avg %.1f max %.1f ms | cpu %.0f%% of one core | MPC redraws seen %d\n",
            el / 1e3, t->shown, t->dropped, t->starved, t->shown / el * 1e3, t->shown ? t->upd / t->shown : 0, t->updmax,
            t->shown ? t->late / t->shown : 0, t->latemax, (cpu_ms() - t->cpu0) / el * 100, t->redraws);
    *t = (struct tally){.t0 = t1, .cpu0 = cpu_ms()};
}

static int play(struct display *d, struct film *f, int pid, int secs, int show) {
    pthread_t th;
    if (pthread_create(&th, 0, decode_thread, f)) { fprintf(stderr, "can't start the decoder\n"); return 1; }
    pthread_mutex_lock(&mu);
    while (ready.n < POOL - 2 && !broken && !stop) pthread_cond_wait(&cv, &mu);
    pthread_mutex_unlock(&mu);

    int rc = 0, waiting = 0;
    struct surface *on = 0;
    double start = now(), end = start + secs * 1e3;
    struct tally t = {.t0 = start, .cpu0 = cpu_ms()}, all = {0};
    while (!stop && now() < end) {
        if (kill(pid, 0) && errno == ESRCH) { fprintf(stderr, "MPC app is gone\n"); rc = 1; break; }
        pthread_mutex_lock(&mu);
        if (broken && !ready.n) { pthread_mutex_unlock(&mu); rc = 1; break; }
        double at = now() - start;
        struct surface *s = 0;
        while (ready.n && ready.s[0]->due <= at) {
            if (s) { idle.s[idle.n++] = s; t.dropped++; all.dropped++; pthread_cond_broadcast(&cv); }
            s = take(&ready);
        }
        double next = ready.n ? ready.s[0]->due - at : 1;
        int empty = !ready.n;
        pthread_mutex_unlock(&mu);
        if (!s) {
            if (empty && !waiting) { t.starved++; all.starved++; waiting = 1; }
            nap(next < 0.2 ? 0.2 : next);
            continue;
        }
        waiting = 0;
        if (show) {
            double u0 = now();
            if (display_show(d, s)) { push(&idle, s); rc = 1; break; }
            double u = now() - u0;
            t.upd += u; if (u > t.updmax) t.updmax = u;
            if (u > SLOW_MS) { fprintf(stderr, "update took %.0f ms, stopping\n", u); push(&idle, s); rc = 1; break; }
        }
        double late = now() - start - s->due;
        t.late += late; if (late > t.latemax) t.latemax = late;
        t.shown++; all.shown++;
        if (on) push(&idle, on); /* off screen now, so it can be reused */
        on = s;
        if (display_mpc_redrew(d)) { t.redraws++; all.redraws++; }
        if (now() - t.t0 >= REPORT_MS) report(&t, now());
    }
    if (now() - t.t0 > 1000) report(&t, now());
    fprintf(stderr, "total: %d shown, %d dropped, %d waits for the decoder, MPC redraws seen %d\n", all.shown, all.dropped, all.starved, all.redraws);
    if (stop) { fprintf(stderr, "stopped early\n"); rc = 1; }
    stop = 1;
    pthread_mutex_lock(&mu); pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu);
    display_close(d); /* give the screen back before anything else */
    pthread_join(th, 0);
    return rc;
}

int main(int argc, char **argv) {
    int bench = argc == 3 && !strcmp(argv[1], "bench"), show = argc == 5 && !strcmp(argv[1], "show"), dry = argc == 5 && !strcmp(argv[1], "dry");
    if (!bench && !show && !dry) { fprintf(stderr, "usage: mpctube-player bench FILE | dry PID SECONDS FILE | show PID SECONDS FILE\n"); return 2; }
    int pid = bench ? 0 : atoi(argv[2]), secs = bench ? 0 : atoi(argv[3]);
    if (!bench && (pid <= 1 || secs < 1 || secs > 3600)) { fprintf(stderr, "bad pid or seconds\n"); return 2; }

    cpu_set_t set;
    CPU_ZERO(&set);
    for (int c = 0; c < 3; c++) CPU_SET(c, &set);
    if (sched_setaffinity(0, sizeof set, &set)) perror("sched_setaffinity");
    struct sigaction sa = {.sa_handler = on_sig};
    sigaction(SIGINT, &sa, 0); sigaction(SIGTERM, &sa, 0); sigaction(SIGHUP, &sa, 0); sigaction(SIGPIPE, &sa, 0);
    av_log_set_level(AV_LOG_WARNING);

    struct display d;
    if (display_open(&d, pid)) return 1;
    static struct surface pool[POOL];
    struct film f;
    if (film_open(&f, argv[argc - 1], &d)) return 1;
    fprintf(stderr, "%s: %ux%u screen at %.1f Hz, layer %u over %u, film %.2f fps\n", argv[1], d.w, d.h, 1e3 / d.refresh_ms, d.plane, d.base, 1e3 / f.frame_ms);

    if (bench) {
        setpriority(PRIO_PROCESS, 0, 10);
        if (display_surface(&d, &scrap)) return 1;
        double t = now(), c = cpu_ms();
        for (int i = 0; i < 2 && !stop; i++) if (one_pass(&f, to_scrap)) return 1;
        t = now() - t; c = cpu_ms() - c;
        fprintf(stderr, "%ld frames in %.1f s: %.0f fps, %.1f ms of processor time each\n", f.decoded, t / 1e3, f.decoded / t * 1e3, c / f.decoded);
        display_close(&d);
        return 0;
    }
    for (int i = 0; i < POOL; i++) { if (display_surface(&d, &pool[i])) return 1; idle.s[idle.n++] = &pool[i]; }
    return play(&d, &f, pid, secs, show);
}

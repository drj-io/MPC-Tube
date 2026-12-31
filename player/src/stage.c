/* mpctube-stage: the video half of the MPC Tube plugin.
 *
 *   mpctube-stage PID CONTENT/
 *
 * The plugin starts this and owns it. It isn't meant to be started by hand:
 *   fd 0  a pipe from the plugin that never carries anything. When it closes, the plugin or the whole MPC app is gone,
 *         and we give the screen back and leave.
 *   fd 3  the shared memory in tube_link.h, where pads and notes arrive.
 *
 * library.c finds the videos and makes ready copies, voice.c has the right picture unpacked in time, mixer.c draws it.
 *
 * A pad that's hit while its copy is still being made shows the loading pictures for a moment: one for each percent,
 * played like a video whose picture follows the copy instead of the clock (cue.card).
 *
 * Two videos can play at once, one over the other (struct side). The newest is on top, unless a pad's layer says otherwise.
 * What nothing covers is a color, or the MPC's own screen: then the picture goes into a see-through buffer.
 *
 * The fast cut: switching the screen to another buffer waits for a refresh, or two if the MPC is drawing as well. So when
 * a video is already up, the first picture of a new one is painted straight into the buffer on screen. That can tear
 * for one refresh. A second thread does the switching, so a hit is never stuck behind it.
 *
 * Download from YouTube (fetch.c) shows a code for a phone in the preview's place, whenever no video plays.
 *
 * MPCTUBE_DRY=folder uses a pretend screen and saves what's on it after every hit, for tests. MPCTUBE_DRIVES and
 * MPCTUBE_COPIES then say which folders to use as drives and for ready copies. */
#define _GNU_SOURCE
#include "display.h"
#include "fetch.h"
#include "speaker.h"
#include "voice.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

#define SLOW_MS 250.0
#define KEEP_LAT 4096
#define NONE (-1)
#define HIDE (-2)

static const char *dry;
static volatile sig_atomic_t stop;
static void on_sig(int s) { (void)s; stop = 1; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static int plugin_gone(void) {
    struct pollfd p = {.fd = 0, .events = POLLIN};
    return poll(&p, 1, 0) > 0 && (p.revents & (POLLHUP | POLLERR | POLLNVAL | POLLIN));
}

/* ---- being a polite guest ---- */
static void settle_in(void) {
#ifdef __linux__
    syscall(SYS_close_range, 4, ~0u, 0); /* anything the MPC app left open, its display and audio above all */
    sched_setscheduler(0, SCHED_OTHER, &(struct sched_param){0});
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int c = 0; c < 3; c++) CPU_SET(c, &set); /* the MPC keeps MIDI and audio on 3-7 */
    if (sched_setaffinity(0, sizeof set, &set)) perror("sched_setaffinity");
    int fd = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC); /* short of memory? we go first, never the MPC app */
    if (fd >= 0) { if (write(fd, "1000", 4) != 4) perror("oom_score_adj"); close(fd); }
#endif
    struct sigaction sa = {.sa_handler = on_sig};
    sigaction(SIGINT, &sa, 0); sigaction(SIGTERM, &sa, 0); sigaction(SIGHUP, &sa, 0); sigaction(SIGPIPE, &sa, 0);
}
static void open_log(void) {
    char name[32] = "/tmp/mpc-tube.log", when[32] = "";
    if (dry) snprintf(name, sizeof name, "stage-%d.log", (int)getpid());
    struct stat st; /* each session adds to the log, because the last one's totals are written just before the next one starts */
    if (!dry && !lstat(name, &st) && st.st_size > 200000) rename(name, "/tmp/mpc-tube.log.old");
    int fd = open(name, O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd >= 0) { dup2(fd, 2); close(fd); }
    setvbuf(stderr, 0, _IOLBF, 0);
    time_t t = time(0);
    struct tm tm;
    if (localtime_r(&t, &tm)) strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm);
    fprintf(stderr, "---- %s, stage %d\n", when, (int)getpid());
}
static int only_one(void) { /* two stages would fight over the same layer */
    int fd = open(dry ? "stage.lock" : "/tmp/mpc-tube.lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    return fd >= 0 && !flock(fd, LOCK_EX | LOCK_NB); /* held until we exit */
}
/* ---- switching buffers, on its own thread because it blocks until the screen refreshes ---- */
static struct display d;
static struct surface buf[4];                /* 0 and 1 are solid, 2 and 3 can be see-through */
#define CLEAR(b) ((b) >> 1)
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int job = NONE, job_done, job_failed; /* guarded by mu */
static struct place going;                   /* so is this: where the picture goes */
static double job_ms;
static void *switcher(void *arg) {
    (void)arg;
    pthread_mutex_lock(&mu);
    for (;;) {
        while (job == NONE || job_done) pthread_cond_wait(&cv, &mu);
        int j = job;
        struct place to = going;
        pthread_mutex_unlock(&mu);
        double t = now();
        int bad = j == HIDE ? display_hide(&d) : display_show_at(&d, &buf[j], to);
        t = now() - t;
        pthread_mutex_lock(&mu);
        job_failed = bad; job_ms = t; job_done = 1;
    }
    return 0;
}
/* The preview's place, in the direction the MPC draws its screen: a quarter turn clockwise on the XL, three on the
 * Live III. `spot` is the corner it plays in: TUBE_PREVIEW says where the lower left one is, and the other three are
 * its mirror image, the same distance from the edges they touch. W and H are the screen the way we talk about it on
 * the page, 1280 across; the screen itself is that turned on its side. */
static struct place corner(int turn, int spot) {
    const int p[4] = {TUBE_PREVIEW}, w = p[2], h = p[3], W = (int)d.h, H = (int)d.w;
    const int x = spot & 1 ? W - p[0] - w : p[0], y = spot & 2 ? p[1] : H - p[1] - h;
    return turn == 3 ? (struct place){y, W - x - w, h, w} : (struct place){H - y - h, x, h, w};
}
static int elsewhere(struct place a, struct place b) { return a.x != b.x || a.y != b.y || a.w != b.w || a.h != b.h; }
static void ask(int j, struct place to) {
    pthread_mutex_lock(&mu);
    job = j; job_done = 0; going = to;
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&mu);
}
static int finished(double *ms, int *bad) { /* the job that just finished, or NONE */
    int j = NONE;
    pthread_mutex_lock(&mu);
    if (job != NONE && job_done) { j = job; *ms = job_ms; *bad = job_failed; job = NONE; }
    pthread_mutex_unlock(&mu);
    return j;
}

/* ---- drawing, shared by three threads ---- */
enum { HELPERS = 2, STRIPS = 12 };
static struct { pthread_mutex_t mu; pthread_cond_t go, done; struct out o[2]; int outs; struct layer l[2]; int n; int64_t behind; int next, left; } crew =
    {.mu = PTHREAD_MUTEX_INITIALIZER, .go = PTHREAD_COND_INITIALIZER, .done = PTHREAD_COND_INITIALIZER, .next = STRIPS};
static void strips(void) { /* crew.mu held */
    while (crew.next < STRIPS) {
        int i = crew.next++, h = crew.o[0].h;
        pthread_mutex_unlock(&crew.mu);
        mix(crew.o, crew.outs, crew.l, crew.n, crew.behind, h * i / STRIPS & ~1, i == STRIPS - 1 ? h : h * (i + 1) / STRIPS & ~1);
        pthread_mutex_lock(&crew.mu);
        if (!--crew.left) pthread_cond_signal(&crew.done);
    }
}
static void *helper(void *x) {
    (void)x;
    pthread_mutex_lock(&crew.mu);
    for (;;) { strips(); pthread_cond_wait(&crew.go, &crew.mu); }
    return 0;
}
/* ---- the videos playing now ---- */
struct side {
    struct voice v;
    uint32_t born;            /* counts hits: the higher one is newer */
    long k;                   /* the picture drawn last, counted from the start of this hit, or NONE */
    AVFrame *pic;             /* that picture */
};
static struct side up[2];
static int running(const struct side *s) { return s->v.cue.reel && !s->v.still; }
static int level(const struct side *s) { return s->v.cue.layer ? s->v.cue.layer : 5; }
static int freezes(const struct side *s) { return running(s) && s->v.style == TUBE_AFTER_HOLD; }
static void drop(struct side *s) { voice_stop(&s->v); av_frame_free(&s->pic); s->k = NONE; }
/* While a pad's start or stop is being moved, that picture shows instead of the videos that were playing. They come back
 * where they would have been, and the pad itself starts over, so you see what you made of it. */
static struct { int note; double t0; uint32_t born; } away[2];
static int naway;
static void send_away(int edited) {
    for (int i = 0; i < 2; i++) if (running(&up[i]) && !up[i].v.cue.card && naway < 2) {
        away[naway].note = up[i].v.note; away[naway].born = up[i].born;
        away[naway++].t0 = up[i].v.note == edited ? -1 : up[i].v.t0;
    }
}
static void bring_back(int after) {
    if (!naway) return;
    drop(&up[0]); drop(&up[1]);
    for (int i = 0; i < naway; i++) {
        struct cue c;
        if (library_cue(away[i].note, &c)) continue;
        voice_start(&up[i].v, &c, away[i].note, away[i].t0 < 0 ? now() : away[i].t0, tube_after(c.style, after), (int)d.w, (int)d.h);
        up[i].born = away[i].born;
    }
    naway = 0;
}
/* The play button of a pad on the page: its video plays in the preview's place, whatever Video says, and everything else
 * makes way. Any hit or STOP ends it. */
static int trying = NONE;                    /* its note */
static void end_try(void) {
    if (trying == NONE) return;
    trying = NONE; naway = 0;
    drop(&up[0]); drop(&up[1]);
}
/* Where a new hit goes: in place of the same pad or its mute group, else beside the other video, else in place of the oldest */
static struct side *side_for(int note, int group) {
    struct side *s = 0;
    for (int i = 0; i < 2; i++) {
        if (!running(&up[i])) { drop(&up[i]); continue; }
        if (up[i].v.note != note && !(group && up[i].v.cue.group == group)) continue;
        if (s) drop(&up[i]); else s = &up[i];
    }
    for (int i = 0; i < 2 && !s; i++) if (!up[i].v.cue.reel) s = &up[i];
    if (!s) s = &up[(int32_t)(up[0].born - up[1].born) > 0];
    drop(s);
    return s;
}
/* Two videos with the same frame rate change pictures together, so each pair is mixed once instead of twice */
static void in_step(struct voice *v, const struct voice *o) {
    double f = v->cue.frame_ms / v->cue.speed, g = o->cue.frame_ms / o->cue.speed, late;
    if (f > g * 1.02 || f < g * .98) return;
    late = (v->t0 - o->t0) / g; late -= (double)(long)late;
    v->t0 += late < .5 ? -late * g : (1 - late) * g;
}

static double paint_sum[2], paint_worst[2], paint_ms; /* paint_ms: the last one */
static long painted[2];
static void paint(int b, int also, struct side **in, AVFrame **pic, int n, int clear) { /* bottom first. also: a second buffer for the same picture, or NONE. clear: the MPC shows where nothing covers */
    double t = now();
    pthread_mutex_lock(&crew.mu);
    crew.outs = 0;
    for (int to = b; to != NONE; to = to == b ? also : NONE) crew.o[crew.outs++] = (struct out){(int)d.w, (int)d.h, CLEAR(to) ? OUT_ARGB : OUT_NV12, (int)buf[to].pitch, buf[to].y, buf[to].uv};
    for (int i = 0; i < n; i++) crew.l[i] = (struct layer){{pic[i]->width, pic[i]->height, pic[i]->data[0], pic[i]->data[1], pic[i]->data[2], pic[i]->linesize[0], pic[i]->linesize[1]}, &in[i]->v.lens};
    crew.n = n; crew.behind = clear ? -1 : (int64_t)in[0]->v.lens.behind;
    crew.next = 0; crew.left = STRIPS;
    pthread_cond_broadcast(&crew.go);
    strips();
    while (crew.left) pthread_cond_wait(&crew.done, &crew.mu);
    pthread_mutex_unlock(&crew.mu);
    paint_ms = t = now() - t;
    paint_sum[n - 1] += t; painted[n - 1]++;
    if (t > paint_worst[n - 1]) paint_worst[n - 1] = t;
}
static void save(int b, int hit, int note) { /* tests only: what's on the pretend screen. Brightness only, or everything if it's see-through */
    char name[64];
    const char *kind = CLEAR(b) ? "argb" : "gray";
    if (hit < 0) snprintf(name, sizeof name, "%s.%s", note < 0 ? "code" : "peek", kind);
    else snprintf(name, sizeof name, "hit-%03d-note-%d.%s", hit, note, kind);
    FILE *f = fopen(name, "wb");
    if (!f) return;
    for (uint32_t y = 0; y < d.h; y++) fwrite(buf[b].y + (size_t)y * buf[b].pitch, CLEAR(b) ? 4 : 1, d.w, f);
    fclose(f);
}

static int alike(int a, int b) { /* tests only */
    int bad = 0;
    for (uint32_t y = 0; y < d.h; y++) bad |= memcmp(buf[a].y + (size_t)y * buf[a].pitch, buf[b].y + (size_t)y * buf[b].pitch, CLEAR(a) ? d.w * 4 : d.w);
    if (!CLEAR(a)) for (uint32_t y = 0; y < d.h / 2; y++) bad |= memcmp(buf[a].uv + (size_t)y * buf[a].pitch, buf[b].uv + (size_t)y * buf[b].pitch, d.w);
    return !bad;
}

static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static double lat[3][KEEP_LAT];
static int nlat[3];
static void report(const char *what, double *l, int n) {
    if (!n) return;
    qsort(l, n, sizeof *l, by_size);
    double sum = 0; int in = 0;
    for (int i = 0; i < n; i++) { sum += l[i]; in += l[i] <= 36; }
    fprintf(stderr, "%s: %d hits, average %.1f, middle %.1f, 95%% within %.1f, worst %.1f ms, %d within 36 ms\n", what, n, sum / n, l[n / 2], l[(int)((n - 1) * .95)], l[n - 1], in);
}

int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "The MPC Tube plugin starts this program. See stage.c\n"); return 2; }
    int pid = atoi(argv[1]);
    const char *content = argv[2];
    char drives[2048] = "", copies[1024] = "";
    settle_in();
    dry = getenv("MPCTUBE_DRY");
    if (dry) { /* before chdir: these may be relative */
        if (getenv("MPCTUBE_DRIVES")) snprintf(drives, sizeof drives, "%s", getenv("MPCTUBE_DRIVES"));
        if (getenv("MPCTUBE_COPIES")) snprintf(copies, sizeof copies, "%s", getenv("MPCTUBE_COPIES"));
        if (chdir(dry)) return 2;
    }
    struct tube_link *l = mmap(0, sizeof *l, PROT_READ | PROT_WRITE, MAP_SHARED, 3, 0);
    if (l == MAP_FAILED || l->magic != TUBE_MAGIC || l->version != TUBE_VERSION || pid <= 1) { fprintf(stderr, "bad start\n"); return TUBE_EXIT_LINK; }
    if (!only_one()) return TUBE_EXIT_BUSY;
    open_log(); /* only now: the log belongs to the stage that has the lock */
    tube_set(&l->trying, 0); tube_set(&l->busy, 0); /* a stage that crashed may have left them */
    tube_set(&l->state, TUBE_LOADING);
    if (dry ? display_open_dry(&d) : display_open(&d, pid)) return TUBE_EXIT_NO_SCREEN;
    if (d.w > 4096 || d.h > 4096 || d.w % 2 || d.h % 2) { fprintf(stderr, "this screen is %u x %u\n", d.w, d.h); return TUBE_EXIT_NO_SCREEN; }
    long mb = library_free_mb();
    if (mb >= 0 && mb < 512) { fprintf(stderr, "not enough free memory\n"); return TUBE_EXIT_MEMORY; }
    for (int i = 0; i < 2; i++) if (display_surface(&d, &buf[i])) return TUBE_EXIT_NO_SCREEN;
    int see = !display_surface_clear(&d, &buf[2]) && !display_surface_clear(&d, &buf[3]);
    if (!see) fprintf(stderr, "no see-through pictures here\n");
    struct library_setup setup = {l, content, drives[0] ? drives : 0, copies[0] ? copies : 0, display_turn(), (int)d.w, (int)d.h};
    pthread_t t;
    int bad = library_open(&setup) || fetch_open(l, content, library_home()) || voices_open() || speaker_open(l) || pthread_create(&t, 0, switcher, 0);
    for (int i = 0; i < HELPERS; i++) bad |= pthread_create(&t, 0, helper, 0);
    if (bad) { fprintf(stderr, "can't start a thread\n"); return TUBE_EXIT_MEMORY; }
    fprintf(stderr, "ready. %ld MB free, screen turned %d\n", mb, setup.turn);
    if (!access(dry ? "listen" : "/tmp/mpc-tube-listen", F_OK)) { fprintf(stderr, "listening: every MIDI message goes in this log\n"); tube_set(&l->listen, 1); }
    if (!access(dry ? "probe" : "/tmp/mpc-tube-probe", F_OK)) { fprintf(stderr, "sound probe: timing how soon after a hit sound could start\n"); tube_set(&l->probe, 1); }
    tube_set(&l->state, TUBE_READY);

    up[0].k = up[1].k = NONE;
    const struct place whole = {0, 0, (int)d.w, (int)d.h};
    int spot = (int)tube_get(&l->spot);       /* the corner the preview plays in. The plugin can move it while we run */
    struct place small = corner(setup.turn, spot), at_now = whole;   /* at_now: where the picture on screen, or on its way there, is */
    int front = NONE, coming = NONE;          /* the buffer on screen, and the job under way (a buffer, HIDE or NONE) */
    int waiting = NONE, hits = 0, overtaken = 0, given = 0, rc = TUBE_EXIT_OK, notready = 0, beat = 0, cards = 0, tries = 0;
    struct side *fresh = 0;                   /* the last hit, until it's on screen */
    uint32_t drawn[2] = {0, 0};               /* which videos the last picture was made of, bottom first */
    unsigned scan = 0;                        /* the phone's code that's on screen, or on its way there. 0: something else is */
    int redo = 0;                             /* draw again, even if no video moved on */
    long dropped = 0;
    int slow = 0, stops = 0, told = 0;
    double struck = 0, opened = 0, slowest = 0, lacking = 0;
    uint64_t struck_ns = 0; uint32_t sound_n = 0, gap_seen = 0;   /* the sound probe */
    int asked = TUBE_VIDEO_FULL;              /* what Video was set to last time */
    int peek = NONE, let_go = 0;              /* the pad being edited. let_go: it was released before it could start */
    double peek_until = 0;
    while (!stop) {
        if (++beat % 20 == 0 && plugin_gone()) break;
        if ((int)tube_get(&l->spot) != spot) {   /* the preview was sent to another corner */
            spot = (int)tube_get(&l->spot);
            small = corner(setup.turn, spot);
            scan = 0;                            /* so the phone's code is drawn again, in the new corner */
        }
        /* 1. did a switch finish? */
        if (coming != NONE) {
            double ms; int failed;
            int j = finished(&ms, &failed);
            if (j != NONE) {
                if (ms > slowest) slowest = ms;
                if (failed || ms > SLOW_MS) { fprintf(stderr, "switch %s after %.0f ms\n", failed ? "failed" : "done", ms); rc = TUBE_EXIT_SCREEN; break; }
                front = j == HIDE ? NONE : j;
                if (dry && front == NONE) unlink("covered");
                else if (dry) { /* tests read which part of the screen is covered */
                    struct place at = at_now;
                    FILE *f = fopen("covered.new", "w");
                    if (f) { fprintf(f, "%d %d %d %d", at.x, at.y, at.w, at.h); fclose(f); rename("covered.new", "covered"); }
                }
                coming = NONE;
                if (fresh && fresh->k != NONE && front != NONE) {
                    double took = now() - struck;
                    if (nlat[1] < KEEP_LAT) lat[1][nlat[1]++] = took;
                    if (dry) save(front, hits, fresh->v.note);
                    tube_set(&l->last_us, (uint32_t)(took * 1e3));
                    tube_set(&l->shown, l->shown + 1);
                    fresh = 0;
                }
            }
        }
        /* 2. notes: within one pass of this loop the newest hit wins, which is what a fast cut wants */
        uint32_t after = tube_get(&l->after);
        struct tube_event e;
        int hit = NONE, card = NONE; /* card: a pad that isn't ready was hit. The screen shows how far it is, unless a video is playing */
        double card_at = 0;
        while (tube_peek(l, &e)) {
            /* Two pads struck at the same tick reach us in one pass, and only the newest hit would survive it. That is
             * right for a fast cut, where a finger has moved on, but wrong for a sequence firing two pads at once: the
             * other one would never play at all, whatever its layer or mute group says. So a hit that lands on top of
             * one already waiting stays in the ring, and starts on the next pass a millisecond or two later. Two
             * videos at once is what the two sides are for. A second strike on the same pad still overtakes. */
            if ((e.kind == TUBE_HIT || e.kind == TUBE_HIT_OR_STOP) && hit != NONE && (int)e.n != hit) break;
            tube_pop(l, &e);
            if (e.kind == TUBE_HEARD) { if (++told <= 3000) fprintf(stderr, "midi %.1f: %02x %d %d\n", e.at_ns / 1e6, e.n >> 16, e.n >> 8 & 255, e.n & 255); continue; }
            if (e.kind == TUBE_PEEK) {
                int what = (int)(e.n >> 16 & 255), on = 0; /* on: this pad is playing, so a new look shows by itself */
                for (int i = 0; i < 2; i++) on |= running(&up[i]) && up[i].v.note == (int)(e.n & 0xffff);
                if ((!running(&up[0]) && !running(&up[1])) || ((e.n & TUBE_TAKE_OVER) && !(on && what == TUBE_STILL_MIDDLE))) { peek = (int)e.n; peek_until = now() + 400; } continue; }
            if (e.kind == TUBE_TRY || e.kind == TUBE_TRY_STOP) {
                if (e.kind == TUBE_TRY_STOP && trying == NONE) continue; /* it was over already */
                trying = NONE; naway = 0; peek = NONE; let_go = 0;
                drop(&up[0]); drop(&up[1]);
                hit = waiting = card = NONE;
                if (e.kind == TUBE_TRY) { tries++; trying = hit = (int)e.n; struck = e.at_ns / 1e6; struck_ns = e.at_ns; }
                continue;
            }
            if (e.kind == TUBE_GET) { fetch_tap(); continue; }
            if (e.kind >= TUBE_BROWSE && e.kind != TUBE_HIT_LOADING) { library_event(&e); continue; }
            if (e.kind == TUBE_HIT || e.kind == TUBE_HIT_OR_STOP) /* a hit on the pad being edited plays it: it looks stopped */
                for (int i = 0; i < naway; i++) if (away[i].t0 < 0 && away[i].note == (int)e.n) { away[i] = away[--naway]; break; }
            bring_back((int)after); /* what the pads do next, they do to the videos that were playing */
            if (e.kind == TUBE_OFF) {
                if (trying != NONE) continue; /* that was the button on the page, not a pad to let go of */
                if ((hit != NONE && (int)e.n == hit) || (waiting != NONE && (int)e.n == waiting)) let_go = 1;
                else for (int i = 0; i < 2; i++) if (running(&up[i]) && up[i].v.cue.style == TUBE_STYLE_HELD && (int)e.n == up[i].v.note) drop(&up[i]);
                continue;
            }
            if (e.kind == TUBE_HIT_LOADING) { hits++; card = (int)e.n; card_at = e.at_ns / 1e6; continue; } /* never in the way of a real hit */
            peek = NONE; let_go = 0;
            if (trying != NONE) { end_try(); hit = waiting = NONE; }
            if (e.kind == TUBE_CLEAR && e.n && ++stops <= 60) fprintf(stderr, "STOP with nothing running (%s)%s\n", e.n == 1 ? "all notes off" : e.n == 2 ? "restarted" : "back to the start", running(&up[0]) || running(&up[1]) ? ": video off the screen" : "");
            if (hit != NONE) overtaken++;
            if (card != NONE) overtaken++;
            hit = waiting = card = NONE;
            if (e.kind == TUBE_CLEAR) { drop(&up[0]); drop(&up[1]); continue; }
            struct side *same = 0;
            for (int i = 0; i < 2; i++) if (e.kind == TUBE_HIT_OR_STOP && freezes(&up[i]) && (int)e.n == up[i].v.note) same = &up[i];
            if (same) drop(same); /* the one below, if there is one, plays on */
            else { hits++; hit = (int)e.n; struck = e.at_ns / 1e6; struck_ns = e.at_ns; }
        }
        int video = (int)tube_get(&l->video);
        if (video != asked && video == TUBE_VIDEO_OFF) { if (trying != NONE) hit = waiting = NONE; end_try(); }
        asked = video;
        if (trying != NONE) video = TUBE_VIDEO_PREVIEW;
        if (video == TUBE_VIDEO_OFF) { drop(&up[0]); drop(&up[1]); hit = peek = card = NONE; naway = 0; }
        struct cue c;
        if (hit == NONE && waiting != NONE && video != TUBE_VIDEO_OFF) hit = waiting; /* a pad that was set a moment ago: its file is being opened */
        waiting = NONE;
        struct side *to = 0;
        if (hit != NONE) {
            if (card != NONE) overtaken++;
            if (library_cue(hit, &c)) {
                if (now() - struck < 400) waiting = hit; else notready++; /* the page says why */
                hit = NONE;
            }
        } else if (card != NONE) {
            if (library_card(card, &c)) notready++;
            else {
                hit = card; struck = card_at;
                if (c.card) { /* the loading picture only shows while no video plays: in a free place, or another loading picture's */
                    int busy = 0;
                    for (int i = 0; i < 2; i++) { if (running(&up[i]) && !up[i].v.cue.card) busy = 1; else if (!to || up[i].v.cue.card) to = &up[i]; }
                    if (busy) { library_done(&c); notready++; hit = NONE; to = 0; }
                }
            }
        }
        if (hit != NONE && c.card) cards++;
        if (hit != NONE && c.style == TUBE_STYLE_HELD && let_go) { library_done(&c); hit = NONE; }
        if (hit != NONE) {
            if (to) drop(to);
            else {
                for (int i = 0; i < 2; i++) if (up[i].v.cue.card) drop(&up[i]); /* a video takes the loading picture's place */
                to = side_for(hit, c.group);
            }
            fresh = to;
            voice_start(&fresh->v, &c, hit, opened = now(), tube_after(c.style, (int)after), (int)d.w, (int)d.h);
            fresh->born = (uint32_t)hits;
            if (tube_get(&l->probe)) { l->sound_hit_ns = struck_ns; tube_set(&l->sound_seq, ++sound_n); }
            struct side *other = &up[fresh == up];
            if (running(other)) in_step(&fresh->v, &other->v);
            if (trying != NONE) fresh = 0; /* no fast cut: the picture on screen may be a big one. And it doesn't count as a hit */
        }
        /* the pad's settings changed: while it plays, or to show what they do. The shelf passes them on within a few ms */
        if (peek != NONE) {
            int note = peek & 0xffff;
            int ok = !library_cue(note, &c);
            if (ok && c.seq == tube_get(&l->pads[note].seq)) {
                send_away(note);
                drop(&up[1]); drop(&up[0]);
                voice_start(&up[0].v, &c, note, now(), TUBE_AFTER_HOLD, (int)d.w, (int)d.h);
                up[0].v.still = peek >> 16 & 255;
                fresh = 0; peek = NONE;
                peek_until = now() + 1300;
            } else { if (ok) library_done(&c); if (now() > peek_until) peek = NONE; }
        } else if (up[0].v.cue.reel && up[0].v.still) {
            if (now() > peek_until) { drop(&up[0]); bring_back((int)after); }
        } else for (int i = 0; i < 2; i++) {
            struct voice *v = &up[i].v;
            if (!v->cue.reel || v->cue.seq == tube_get(&l->pads[v->note].seq)) continue;
            int ok = !library_cue(v->note, &c);
            if (c.seq == v->cue.seq) { if (ok) library_done(&c); }
            else if (!ok) drop(&up[i]); /* the pad was cleared */
            else if (voice_follow(v, &c, now(), (int)d.w, (int)d.h)) { up[i].k = NONE; redo = 1; }
        }
        /* 3. keep the screen up to date */
        double at = now();
        for (int i = 0; i < 2; i++) { /* a voice that is sounding takes its time from the sound, so the two cannot drift apart */
            struct voice *v = &up[i].v;
            double heard;
            if (v->cue.reel && !v->still && !v->cue.card && speaker_elapsed(v->serial, &heard)) v->t0 = at - heard;
        }
        struct side *in[2]; /* bottom first */
        int n = 0;
        for (int i = 0; i < 2; i++) {
            if (running(&up[i])) up[i].v.style = tube_after(up[i].v.cue.style, (int)after);
            if (up[i].v.cue.reel && voice_at(&up[i].v, at) < 0) drop(&up[i]);
            if (up[i].v.cue.reel) in[n++] = &up[i];
        }
        if (trying != NONE && !n && waiting == NONE) trying = NONE; /* it's over */
        int busy = naway > 0;
        for (int i = 0; i < n; i++) busy |= !in[i]->v.still && !in[i]->v.cue.card;
        tube_set(&l->trying, (uint32_t)(trying + 1)); tube_set(&l->busy, trying == NONE && busy);
        int plays = (n > 0 && !in[0]->v.cue.card) || (n > 1 && !in[1]->v.cue.card);
        library_playing(plays); /* copying goes on behind a loading picture */
        fetch_playing(plays);
        int still = n && in[0]->v.still;
        if (n == 2 && (level(in[0]) > level(in[1]) || (level(in[0]) == level(in[1]) && (int32_t)(in[0]->born - in[1]->born) > 0))) { struct side *x = in[0]; in[0] = in[1]; in[1] = x; }
        if (n == 2 && lens_solid(&in[1]->v.lens, (int)d.w, (int)d.h)) { /* the top one hides the other, which only needs its pictures again just before it reappears */
            if (voice_at(&in[1]->v, at + 150) < 0) { long k; AVFrame *f = voice_picture(&in[0]->v, at, &k); av_frame_free(&f); }
            av_frame_free(&in[0]->pic); in[0]->k = NONE; /* old by the time it's seen again */
            in[0] = in[1]; n = 1;
        }
        if (fresh && !(n && fresh == in[0]) && !(n == 2 && fresh == in[1])) fresh = 0; /* it's over already, or hidden */
        if (!n) {
            lacking = 0; drawn[0] = drawn[1] = 0;
            /* The phone's code is part of the Download from YouTube view. Tap Change folder and that view is gone from
             * the page, so the code comes off the screen too and whatever was behind it is back. Cancel brings it
             * back. The download goes on either way. */
            unsigned want = library_browsing() ? 0u : fetch_code();
            if (coming == NONE && want && want != scan) {
                int b = front == 0;
                fetch_paint(&buf[b], (int)d.w, (int)d.h, setup.turn);
                if (dry) save(b, -1, -1);
                scan = want;
                ask(coming = b, small); at_now = small;
            } else if (coming == NONE && !want && front != NONE) { ask(coming = HIDE, whole); scan = 0; }
        } else {
            scan = 0; /* a video takes its place. It comes back afterwards */
            if (still) video = TUBE_VIDEO_PREVIEW; /* the page being edited stays usable */
            struct place to = video == TUBE_VIDEO_PREVIEW ? small : whole;
            int clear = see && in[0]->v.cue.look.behind == BEHIND_MPC && !lens_solid(&in[0]->v.lens, (int)d.w, (int)d.h);
            int lit = coming != HIDE && (front != NONE || coming != NONE);
            /* a solid picture can go into a see-through buffer, but not the other way around */
            int quick = fresh && fresh->k == NONE && lit && (front == NONE || CLEAR(front) >= clear) && (coming == NONE || CLEAR(coming) >= clear);
            if (coming == NONE || quick) {
                AVFrame *pic[2] = {0, 0};
                long k[2] = {NONE, NONE};
                int new = redo || drawn[0] != in[0]->v.serial || drawn[1] != (n == 2 ? in[1]->v.serial : 0), go = 1;
                for (int i = 0; i < n; i++) {
                    pic[i] = voice_picture(&in[i]->v, at, &k[i]);
                    if (pic[i] && (in[i]->k == NONE || k[i] > in[i]->k)) { new = 1; continue; }
                    av_frame_free(&pic[i]);
                    k[i] = in[i]->k;
                    if (in[i]->pic) pic[i] = av_frame_clone(in[i]->pic);
                    if (!pic[i]) { go = 0; if (!lacking) lacking = at; }
                }
                if (go) lacking = 0;
                else if (n == 2 && at - lacking > 60 && (pic[0] || pic[1])) { /* one of the two can't keep up: go on without it */
                    int i = pic[0] ? 0 : 1;
                    if (in[i]->k == NONE || k[i] > in[i]->k) { in[0] = in[i]; pic[0] = pic[i]; k[0] = k[i]; pic[1] = 0; n = 1; go = 1; }
                }
                if (go && new && quick && (front != NONE || coming != NONE)) { /* the fast cut: into whatever is on screen, and whatever is about to be */
                    int first = front != NONE ? front : coming, second = front != NONE && coming != front ? coming : NONE;
                    paint(first, second, in, pic, n, clear);
                    if (dry && second != NONE && CLEAR(first) == CLEAR(second) && !alike(first, second)) fprintf(stderr, "FAIL: the picture on screen and the next one differ\n");
                    double took = display_next_refresh(&d, now()) - struck;
                    if (took > 25 && ++slow <= 40) fprintf(stderr, "slow hit %d, note %d: %.1f ms. Opened after %.1f, %d drawn in %.1f, first picture %s\n", hits, fresh->v.note, took, opened - struck, n, paint_ms, fresh->v.cue.head[0] ? "kept ready" : "not kept yet");
                    if (nlat[0] < KEEP_LAT) lat[0][nlat[0]++] = took;
                    if (dry) save(front != NONE ? front : coming, hits, fresh->v.note);
                    tube_set(&l->last_us, (uint32_t)(took * 1e3));
                    tube_set(&l->shown, l->shown + 1);
                    fresh = 0;
                } else if (go && new && coming == NONE) {
                    int b = clear * 2 + (front == clear * 2);
                    for (int i = 0; i < n; i++) if (in[i]->k != NONE && !in[i]->v.cue.card && in[i]->v.cue.speed <= 1 && k[i] > in[i]->k + 1) dropped += k[i] - in[i]->k - 1;
                    paint(b, NONE, in, pic, n, clear);
                    if (dry && still) save(b, -1, in[0]->v.note);
                    given++;
                    ask(coming = b, to); at_now = to;
                } else {
                    /* Full or Preview was tapped, or the preview moved to another corner, while a picture stands still */
                    if (coming == NONE && front != NONE && elsewhere(at_now, to)) { ask(coming = front, to); at_now = to; }
                    go = 0;
                }
                if (go) {
                    for (int i = 0; i < n; i++) { AVFrame *old = in[i]->pic; in[i]->pic = pic[i]; in[i]->k = k[i]; pic[i] = old; }
                    drawn[0] = in[0]->v.serial; drawn[1] = n == 2 ? in[1]->v.serial : 0;
                    redo = 0;
                }
                av_frame_free(&pic[0]); av_frame_free(&pic[1]);
            }
        }
        {   /* what is sounding, when it changes. A dup each time would be a syscall a millisecond for nothing */
            static uint32_t was[4];
            uint32_t is[4] = {running(&up[0]) ? up[0].v.serial : 0, up[0].v.cue.seq, running(&up[1]) ? up[1].v.serial : 0, up[1].v.cue.seq};
            if (memcmp(was, is, sizeof was)) { memcpy(was, is, sizeof was); speaker_voices(&up[0].v, &up[1].v, now()); }
        }
        if (tube_get(&l->probe)) { uint32_t g = tube_get(&l->gap_seq);
            if (g != gap_seen) { gap_seen = g; if (nlat[2] < KEEP_LAT) lat[2][nlat[2]++] = tube_get(&l->gap_us) / 1e3; } }
        nanosleep(&(struct timespec){.tv_nsec = n || coming != NONE ? 1000000 : 2000000}, 0);
    }
    alarm(2); /* whatever happens below, be gone by then: the MPC can't restart while we hold its display connection */
    signal(SIGALRM, SIG_DFL);
    if (coming != NONE) { double ms; int failed; for (int i = 0; i < 300 && finished(&ms, &failed) == NONE; i++) nanosleep(&(struct timespec){.tv_nsec = 1000000}, 0); }
    display_close(&d); /* screen first */
    fprintf(stderr, "%d hits, %d overtaken by a newer one, %d not ready, %d shown as loading, %d tried on the page | %d frames shown, %ld dropped | slowest switch %.1f ms\n", hits, overtaken, notready, cards, tries, given, dropped, slowest);
    for (int i = 0; i < 2; i++) if (painted[i]) fprintf(stderr, "drawing %s: %ld times, average %.1f, worst %.1f ms\n", i ? "two videos at once" : "one video", painted[i], paint_sum[i] / painted[i], paint_worst[i]);
    report("cut while a video was up (fast)", lat[0], nlat[0]);
    report("first picture over the MPC's screen", lat[1], nlat[1]);
    report("sound could start after a hit", lat[2], nlat[2]);
    if (speaker_starved()) fprintf(stderr, "the sound ring was short %u times\n", speaker_starved());
    speaker_close();
    _exit(rc); /* the other threads may be busy with a file */
}

/* mpctube-stage: the video half of the MPC Tube plugin.
 *
 *   mpctube-stage PID CLIP SCENES
 *
 * The plugin starts this and owns it. It isn't meant to be started by hand:
 *   fd 0  a pipe from the plugin that never carries anything. When it closes, the plugin or the whole MPC app is gone,
 *         and we give the screen back and leave.
 *   fd 3  the shared memory in tube_link.h, where the notes arrive.
 *
 * The clip is cut into SCENES equal parts, all unpacked into memory first, so a hit never waits for the decoder.
 *
 * The fast cut: switching the screen to another buffer waits for a refresh, or two if the MPC is drawing as well. So when
 * a video is already up, the first picture of a new scene is painted straight into the buffer on screen. That can tear
 * for one refresh. A second thread does the switching, so a hit is never stuck behind it.
 *
 * MPCTUBE_DRY=folder uses a pretend screen and saves what's on it after every hit, for tests. */
#define _GNU_SOURCE
#include "display.h"
#include "film.h"
#include "tube_link.h"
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
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

#define SLOW_MS 250.0
#define MAXFRAMES 600
#define KEEP_LAT 4096
#define SPARE_MB 512     /* leave the MPC at least this much memory */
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
    char name[32] = "/tmp/mpc-tube.log";
    if (dry) snprintf(name, sizeof name, "stage-%d.log", (int)getpid());
    int fd = open(name, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd >= 0) { dup2(fd, 2); close(fd); }
    setvbuf(stderr, 0, _IOLBF, 0);
}
static int only_one(void) { /* two stages would fight over the same layer */
    int fd = open(dry ? "stage.lock" : "/tmp/mpc-tube.lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    return fd >= 0 && !flock(fd, LOCK_EX | LOCK_NB); /* held until we exit */
}
static long free_mb(void) {
    long kb = -1;
    char line[128];
    FILE *f = fopen("/proc/meminfo", "re");
    if (!f) return -1;
    while (fgets(line, sizeof line, f) && sscanf(line, "MemAvailable: %ld", &kb) != 1) {}
    fclose(f);
    return kb < 0 ? -1 : kb / 1024;
}

/* ---- the unpacked clip ---- */
static struct surface reel[MAXFRAMES];
static int frames, no_memory;
static int keep(struct film *f, void *ctx) {
    (void)ctx;
    if (stop || plugin_gone()) return 1;
    if (frames == MAXFRAMES) { fprintf(stderr, "clip is longer than %d frames\n", MAXFRAMES); return -1; }
    size_t y = (size_t)f->w * f->h;
    long mb = frames % 32 ? SPARE_MB : free_mb();
    uint8_t *p = mb >= 0 && mb < SPARE_MB ? 0 : malloc(y * 3 / 2);
    if (!p) { no_memory = 1; return -1; }
    reel[frames] = (struct surface){.pitch = f->w, .y = p, .uv = p + y};
    film_copy(f, &reel[frames++]);
    return 0;
}

/* ---- switching buffers, on its own thread because it blocks until the screen refreshes ---- */
static struct display d;
static struct surface buf[2];
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int job = NONE, job_done, job_failed; /* guarded by mu */
static double job_ms;
static void *switcher(void *arg) {
    (void)arg;
    pthread_mutex_lock(&mu);
    for (;;) {
        while (job == NONE || job_done) pthread_cond_wait(&cv, &mu);
        int j = job;
        pthread_mutex_unlock(&mu);
        double t = now();
        int bad = j == HIDE ? display_hide(&d) : display_show(&d, &buf[j]);
        t = now() - t;
        pthread_mutex_lock(&mu);
        job_failed = bad; job_ms = t; job_done = 1;
    }
    return 0;
}
static void ask(int j) {
    pthread_mutex_lock(&mu);
    job = j; job_done = 0;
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

static void paint(int b, const struct surface *s) {
    for (uint32_t y = 0; y < d.h; y++) memcpy(buf[b].y + (size_t)y * buf[b].pitch, s->y + (size_t)y * s->pitch, d.w);
    for (uint32_t y = 0; y < d.h / 2; y++) memcpy(buf[b].uv + (size_t)y * buf[b].pitch, s->uv + (size_t)y * s->pitch, d.w);
}
static void save(int b, int hit, int scene) { /* tests only: what's on the pretend screen, brightness only */
    char name[64];
    snprintf(name, sizeof name, "hit-%03d-scene-%d.gray", hit, scene + 1);
    FILE *f = fopen(name, "wb");
    if (!f) return;
    for (uint32_t y = 0; y < d.h; y++) fwrite(buf[b].y + (size_t)y * buf[b].pitch, 1, d.w, f);
    fclose(f);
}

static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static double lat[2][KEEP_LAT];
static int nlat[2];
static void report(const char *what, double *l, int n) {
    if (!n) return;
    qsort(l, n, sizeof *l, by_size);
    double sum = 0; int in = 0;
    for (int i = 0; i < n; i++) { sum += l[i]; in += l[i] <= 36; }
    fprintf(stderr, "%s: %d hits, average %.1f, middle %.1f, 95%% within %.1f, worst %.1f ms, %d within 36 ms\n", what, n, sum / n, l[n / 2], l[(int)((n - 1) * .95)], l[n - 1], in);
}

int main(int argc, char **argv) {
    if (argc != 4) { fprintf(stderr, "The MPC Tube plugin starts this program. See stage.c\n"); return 2; }
    int pid = atoi(argv[1]), scenes = atoi(argv[3]);
    const char *clip = argv[2];
    dry = getenv("MPCTUBE_DRY");
    if (dry && chdir(dry)) { perror(dry); return 2; }
    settle_in();
    struct tube_link *l = mmap(0, sizeof *l, PROT_READ | PROT_WRITE, MAP_SHARED, 3, 0);
    if (l == MAP_FAILED || l->magic != TUBE_MAGIC || l->version != TUBE_VERSION || pid <= 1 || scenes < 1 || scenes > TUBE_SCENES) { fprintf(stderr, "bad start\n"); return TUBE_EXIT_LINK; }
    if (!only_one()) return TUBE_EXIT_BUSY;
    open_log(); /* not before: the log belongs to the one that's running */
    tube_set(&l->state, TUBE_LOADING);

    /* unpack first, and only then touch the display */
    struct film f;
    double t = now();
    if (film_open(&f, clip, 800, 1280)) return TUBE_EXIT_CLIP;
    int r = film_pass(&f, keep, 0);
    if (r > 0) return TUBE_EXIT_OK; /* told to stop */
    if (no_memory) { fprintf(stderr, "not enough free memory\n"); return TUBE_EXIT_MEMORY; }
    int len = frames / scenes;
    if (r || !len) return TUBE_EXIT_CLIP;
    fprintf(stderr, "%d frames ready in %.1f s\n", frames, (now() - t) / 1e3);
    if ((dry ? display_open_dry(&d) : display_open(&d, pid)) || display_surface(&d, &buf[0]) || display_surface(&d, &buf[1])) return TUBE_EXIT_NO_SCREEN;
    if (d.w != f.w || d.h != f.h) { fprintf(stderr, "this screen is %u x %u\n", d.w, d.h); return TUBE_EXIT_NO_SCREEN; }
    pthread_t th;
    if (pthread_create(&th, 0, switcher, 0)) return TUBE_EXIT_NO_SCREEN;
    tube_set(&l->tail, tube_get(&l->head)); /* hits from before we were ready are old news */
    tube_set(&l->state, TUBE_READY);

    int scene = NONE, k = 0, shown_k = NONE;  /* what should play, and the last frame handed over */
    int front = NONE, coming = NONE;          /* the buffer on screen, and the job under way (a buffer, HIDE or NONE) */
    int hits = 0, overtaken = 0, dropped = 0, given = 0, rc = TUBE_EXIT_OK, fresh = 0;
    double t0 = 0, struck = 0, slowest = 0;
    while (!stop && !plugin_gone()) {
        /* 1. did a switch finish? */
        if (coming != NONE) {
            double ms; int bad;
            int j = finished(&ms, &bad);
            if (j != NONE) {
                if (ms > slowest) slowest = ms;
                if (bad || ms > SLOW_MS) { fprintf(stderr, "switch %s after %.0f ms\n", bad ? "failed" : "done", ms); rc = TUBE_EXIT_SCREEN; break; }
                front = j == HIDE ? NONE : j;
                if (dry && front == NONE) unlink("covered");
                else if (dry) close(open("covered", O_CREAT | O_WRONLY | O_CLOEXEC, 0600));
                coming = NONE;
                if (fresh && front != NONE) {
                    double took = now() - struck;
                    if (nlat[1] < KEEP_LAT) lat[1][nlat[1]++] = took;
                    if (dry) save(front, hits, scene);
                    tube_set(&l->last_us, (uint32_t)(took * 1e3));
                    tube_set(&l->shown, l->shown + 1);
                    fresh = 0;
                }
            }
        }
        /* 2. notes: the newest wins */
        uint32_t after = tube_get(&l->after);
        struct tube_event e;
        int hit = 0;
        while (tube_pop(l, &e)) {
            if (hit) overtaken++;
            hit = 0;
            if (e.kind == TUBE_CLEAR) scene = NONE;
            else if (e.kind == TUBE_HIT_OR_STOP && after != TUBE_AFTER_MPC && (int)e.scene == scene) scene = NONE;
            else if (e.scene < (uint32_t)scenes) { hits++; hit = 1; scene = (int)e.scene; struck = e.at_ns / 1e6; }
        }
        if (!tube_get(&l->video)) { scene = NONE; hit = 0; }
        if (scene == NONE) fresh = 0;
        if (hit) {
            t0 = now(); k = 0; shown_k = NONE; fresh = 1;
            int lit = coming != HIDE && (front != NONE || coming != NONE);
            if (lit) { /* the fast cut: into whatever is on screen, and whatever is about to be */
                const struct surface *s = &reel[scene * len];
                if (front != NONE) paint(front, s);
                if (coming != NONE) paint(coming, s);
                double took = display_next_refresh(&d, now()) - struck;
                shown_k = 0;
                if (nlat[0] < KEEP_LAT) lat[0][nlat[0]++] = took;
                if (dry) save(front != NONE ? front : coming, hits, scene);
                tube_set(&l->last_us, (uint32_t)(took * 1e3));
                tube_set(&l->shown, l->shown + 1);
                fresh = 0;
            }
        }
        /* 3. time passes */
        if (scene != NONE) {
            k = (int)((now() - t0) / f.frame_ms);
            if (k >= len) {
                if (after == TUBE_AFTER_LOOP) { long n = k / len; t0 += n * len * f.frame_ms; k -= n * len; shown_k = shown_k == NONE ? NONE : -len; }
                else if (after == TUBE_AFTER_HOLD) k = len - 1;
                else scene = NONE;
            }
        }
        /* 4. keep the screen up to date */
        if (coming == NONE) {
            if (scene == NONE) {
                if (front != NONE) ask(coming = HIDE);
            } else if (front == NONE || k != shown_k) {
                int b = front == 0;
                if (shown_k >= 0 && k > shown_k + 1) dropped += k - shown_k - 1;
                paint(b, &reel[scene * len + k]);
                shown_k = k;
                given++;
                ask(coming = b);
            }
        }
        nanosleep(&(struct timespec){.tv_nsec = 1000000}, 0);
    }
    alarm(2); /* whatever happens below, be gone by then: the MPC can't restart while we hold its display connection */
    signal(SIGALRM, SIG_DFL);
    if (coming != NONE) { double ms; int bad; for (int i = 0; i < 300 && finished(&ms, &bad) == NONE; i++) nanosleep(&(struct timespec){.tv_nsec = 1000000}, 0); }
    display_close(&d); /* screen first */
    fprintf(stderr, "%d hits, %d overtaken by a newer one | %d frames shown, %d dropped | slowest switch %.1f ms\n", hits, overtaken, given, dropped, slowest);
    report("cut while a video was up (fast)", lat[0], nlat[0]);
    report("first picture over the MPC's screen", lat[1], nlat[1]);
    _exit(rc); /* the switcher thread is still parked */
}

/* keyed-glass: can the MPC mix our videos over its own screen, and how fast?
 *
 *   bench make  IN OUT [THREADS]         make a ready copy and time it
 *   bench speed A B                      time unpacking and mixing, without touching the screen
 *   bench show  PID A B TEST:SECONDS...  put it on the screen (PID of the MPC app) or `show 0` for the pretend screen
 *        over    A keyed over the MPC's own screen
 *        window  A in a small window
 *        two     A keyed over B, full screen
 * Runs on cores 0 to 2. Stops by itself, on SIGTERM, or if the MPC app goes away. */
#define _GNU_SOURCE
#include "../../player/src/display.h"
#include "../../player/src/mixer.h"
#include "../../player/src/ready.h"
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop;
static void on_sig(int s) { (void)s; stop = 1; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void until(double ms) { double w = ms - now(); if (w > 0) nanosleep(&(struct timespec){(time_t)(w / 1e3), (long)(fmod(w, 1e3) * 1e6)}, 0); }

/* three helpers share the rows of a picture, or take a video each */
enum { T = 3 };
struct crew { pthread_t t[T]; pthread_mutex_t mu; pthread_cond_t go, done; void (*fn)(void *, int); void *arg; int n, next, left; } c = {.mu = PTHREAD_MUTEX_INITIALIZER, .go = PTHREAD_COND_INITIALIZER, .done = PTHREAD_COND_INITIALIZER};
static void *helper(void *x) {
    (void)x;
    pthread_mutex_lock(&c.mu);
    for (;;) {
        while (c.next >= c.n) pthread_cond_wait(&c.go, &c.mu);
        int i = c.next++;
        pthread_mutex_unlock(&c.mu);
        c.fn(c.arg, i);
        pthread_mutex_lock(&c.mu);
        if (!--c.left) pthread_cond_signal(&c.done);
    }
    return 0;
}
static void share(void (*fn)(void *, int), void *arg, int n) {
    pthread_mutex_lock(&c.mu);
    c.fn = fn; c.arg = arg; c.next = 0; c.n = c.left = n;
    pthread_cond_broadcast(&c.go);
    while (c.left) pthread_cond_wait(&c.done, &c.mu);
    c.n = 0;
    pthread_mutex_unlock(&c.mu);
}
static struct ready vid[2];
static struct unpacker un[2];
static uint32_t want[2];
static int bad;
static void unpack(void *a, int i) { (void)a; if (unpacker_get(&un[i], &vid[i], want[i] % vid[i].head.frames)) bad = 1; }
struct strip { const struct out *o; struct layer l[2]; int n; int64_t behind; };
enum { STRIPS = 12 };
static void strip(void *a, int i) { struct strip *s = a; int h = s->o->h; mix(s->o, s->l, s->n, s->behind, h * i / STRIPS & ~1, i == STRIPS - 1 ? h : h * (i + 1) / STRIPS & ~1); }
static struct pic pic_of(int i) { AVFrame *f = un[i].pic; return (struct pic){f->width, f->height, f->data[0], f->data[1], f->data[2], f->linesize[0], f->linesize[1]}; }

static int tell(double d, void *x) { (void)x; fprintf(stderr, "\r%3.0f%%", d * 100); return stop; }
static int make(const char *in, const char *out, int threads) {
    struct ready_cost k;
    int r = ready_make(in, out, display_turn(), threads, tell, 0, &k);
    if (r) return 1;
    fprintf(stderr, "\r%s: %ld pictures in, %ld out, %.1f s (%.0f a second). Reading %.1f, scaling %.1f, turning %.1f, writing %.1f ms each. %.0f KB each\n", out, k.in, k.out, k.total_ms / 1e3,
            k.in / k.total_ms * 1e3, k.read_ms / k.in, k.scale_ms / k.out, k.turn_ms / k.out, k.code_ms / k.out, k.bytes / 1024. / k.out);
    return 0;
}
static int load(char **path) {
    for (int i = 0; i < 2; i++) {
        if (ready_open(&vid[i], path[i]) || unpacker_open(&un[i])) { fprintf(stderr, "can't open %s\n", path[i]); return -1; }
        fprintf(stderr, "%s: %u x %u, %u pictures, %.1f ms each\n", path[i], vid[i].head.w, vid[i].head.h, vid[i].head.frames, vid[i].head.frame_ms);
    }
    return 0;
}
static struct lens lens[2];
static void look(int i, struct look k, int w, int h) { lens_make(&lens[i], &k, vid[i].head.w, vid[i].head.h, w, h); }

static int speed(void) {
    double t = now(), one = 0, all; int n = 0;
    for (want[0] = 0; now() - t < 2500; want[0]++, n++) unpack(0, 0);
    fprintf(stderr, "unpacking, one core: %.1f ms a picture\n", one = (now() - t) / n);
    t = now(); n = 0;
    for (want[0] = want[1] = 0; now() - t < 2500; want[0]++, want[1]++, n++) share(unpack, 0, 2);
    fprintf(stderr, "unpacking two videos at once: %.1f ms a pair\n", (now() - t) / n);
    uint8_t *mem = malloc(800 * 1280 * 4);
    struct { const char *name; struct look k; int n, kind; } tests[] = {
        {"as it is", LOOK_PLAIN, 1, OUT_NV12}, {"recolored (After Dark)", LOOK_PLAIN, 1, OUT_NV12}, {"zoomed 130%", LOOK_PLAIN, 1, OUT_NV12},
        {"keyed over a color", LOOK_PLAIN, 1, OUT_NV12}, {"keyed over the MPC", LOOK_PLAIN, 1, OUT_ARGB}, {"keyed over a second video", LOOK_PLAIN, 2, OUT_NV12},
        {"the lot: zoomed, recolored, keyed, two videos", LOOK_PLAIN, 2, OUT_NV12}, {"the lot, see-through", LOOK_PLAIN, 2, OUT_ARGB}};
    tests[1].k.dark = 100; tests[2].k.zoom = 130; for (int i = 3; i < 8; i++) tests[i].k.key = 1;
    for (int i = 6; i < 8; i++) { tests[i].k.zoom = 130; tests[i].k.dark = 60; }
    for (unsigned i = 0; i < sizeof tests / sizeof *tests; i++) {
        struct out o = {800, 1280, tests[i].kind, tests[i].kind ? 3200 : 800, mem, mem + 800 * 1280};
        look(0, i > 5 ? tests[i].k : LOOK_PLAIN, 800, 1280); look(1, tests[i].k, 800, 1280);
        struct look k = tests[i].k; if (tests[i].n == 1) look(0, k, 800, 1280);
        struct strip s = {&o, {{pic_of(0), &lens[0]}, {pic_of(1), &lens[1]}}, tests[i].n, tests[i].kind ? -1 : 0};
        t = now(); n = 0; for (; now() - t < 700; n++) for (int j = 0; j < STRIPS; j++) strip(&s, j);
        one = (now() - t) / n;
        t = now(); n = 0; for (; now() - t < 700; n++) share(strip, &s, STRIPS);
        all = (now() - t) / n;
        fprintf(stderr, "mixing, %s: %.1f ms on one core, %.1f ms on three\n", tests[i].name, one, all);
    }
    return bad;
}

static int show(int pid, int n, char **tests) {
    struct display d;
    if (pid ? display_open(&d, pid) : display_open_dry(&d)) return 1;
    struct surface buf[2][2];
    for (int i = 0; i < 2; i++) if (display_surface(&d, &buf[0][i]) || display_surface_clear(&d, &buf[1][i])) return 1;
    fprintf(stderr, "screen %u x %u, layer %u over the MPC's %u\n", d.w, d.h, d.plane, d.base);
    int rc = 0;
    for (int a = 0; a < n && !stop && !rc; a++) {
        char name[16]; int secs;
        if (sscanf(tests[a], "%15[a-z]:%d", name, &secs) != 2 || secs < 1 || secs > 30) { fprintf(stderr, "what's %s?\n", tests[a]); rc = 2; break; }
        int over = !strcmp(name, "over"), two = !strcmp(name, "two"), kind = over ? OUT_ARGB : OUT_NV12;
        struct look key = LOOK_PLAIN; key.key = over || two;
        look(0, key, d.w, d.h);
        if (two) look(1, LOOK_PLAIN, d.w, d.h);
        struct place full = {0, 0, d.w, d.h}, small = {(int)d.w - 40 - 260, 60, 260, 416};
        double t0 = now(), step = vid[0].head.frame_ms, un_ms = 0, mix_ms = 0, show_ms = 0, worst = 0;
        long shown = 0, dropped = 0, last = -1;
        for (int b = 0; !stop && now() - t0 < secs * 1e3; b ^= 1) {
            long k = (long)((now() - t0) / step);
            if (k == last) { until(t0 + (k + 1) * step); continue; }
            if (last >= 0) dropped += k - last - 1;
            last = k;
            want[0] = want[1] = (uint32_t)k;
            double t = now(), w = t;
            share(unpack, 0, two ? 2 : 1);
            un_ms += now() - t; t = now();
            if (bad) { fprintf(stderr, "can't unpack\n"); rc = 1; break; }
            struct surface *s = &buf[kind][b];
            struct out o = {d.w, d.h, kind, s->pitch, s->y, s->uv};
            struct layer A = {pic_of(0), &lens[0]}, B = {pic_of(two), &lens[two]};
            struct strip st = {&o, {two ? B : A, A}, two ? 2 : 1, over ? -1 : 0};
            share(strip, &st, STRIPS);
            mix_ms += now() - t; t = now();
            if (pid && kill(pid, 0)) { fprintf(stderr, "the MPC app is gone\n"); rc = 1; break; }
            if (display_show_at(&d, s, strcmp(name, "window") ? full : small)) { rc = 1; break; }
            double sm = now() - t; show_ms += sm;
            if (sm > 250) { fprintf(stderr, "switch took %.0f ms, stopping\n", sm); rc = 1; break; }
            if (now() - w > worst) worst = now() - w;
            shown++;
        }
        fprintf(stderr, "%s: %ld shown, %ld dropped. Unpacking %.1f, mixing %.1f, switching %.1f ms on average, slowest picture %.1f ms\n", name, shown, dropped,
                un_ms / shown, mix_ms / shown, show_ms / shown, worst);
        if (display_hide(&d)) rc = 1;
        if (a + 1 < n) until(now() + 1000);
    }
    display_close(&d);
    return rc;
}

int main(int argc, char **argv) {
#ifdef __linux__
    cpu_set_t set; CPU_ZERO(&set);
    for (int i = 0; i < 3; i++) CPU_SET(i, &set);
    if (sched_setaffinity(0, sizeof set, &set)) { perror("cores"); return 1; }
#endif
    if (nice(5) == -1) {}
    struct sigaction sa = {.sa_handler = on_sig};
    sigaction(SIGINT, &sa, 0); sigaction(SIGTERM, &sa, 0); sigaction(SIGHUP, &sa, 0); sigaction(SIGPIPE, &sa, 0);
    alarm(150);
    if (argc >= 4 && !strcmp(argv[1], "make")) return make(argv[2], argv[3], argc > 4 ? atoi(argv[4]) : T);
    for (int i = 0; i < T; i++) pthread_create(&c.t[i], 0, helper, 0);
    if (argc == 4 && !strcmp(argv[1], "speed")) return load(argv + 2) || speed();
    if (argc > 5 && !strcmp(argv[1], "show")) return load(argv + 3) || show(atoi(argv[2]), argc - 5, argv + 5);
    fprintf(stderr, "see the top of bench.c\n");
    return 2;
}

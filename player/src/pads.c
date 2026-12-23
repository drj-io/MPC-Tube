/* mpctube-pads: hit a pad, get a picture. A prototype.
 *
 *   mpctube-pads dry  PID WAIT PLAY FILE SCENES   screen untouched
 *   mpctube-pads show PID WAIT PLAY FILE SCENES
 *   mpctube-pads tap  COUNT GAP_MS                send test hits to a running mpctube-pads
 *
 * Appears on the MPC as the MIDI device "MPC Tube". The film is cut into SCENES equal parts. The first new note gets the
 * first scene, the next new note the second, and so on. A hit plays its scene once from the top, and a new hit cuts to its
 * own. When a scene ends, the MPC's screen comes back.
 *
 * Waits up to WAIT seconds for the first hit, then runs for PLAY seconds. Every frame is unpacked into memory first
 * (1.5 MB each), so a hit never waits for the decoder. */
#define _GNU_SOURCE
#include "display.h"
#include "film.h"
#include "midi.h"
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define SLOW_MS 250.0
#define MAXHITS 4096
#define MAXFRAMES 600

static volatile sig_atomic_t stop;
static void on_sig(int s) { (void)s; stop = 1; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv;
static struct midi_note last_hit;
static double hit_at;       /* when the newest hit reached us */
static int waiting_hits, midi_dead;

static void *midi_thread(void *arg) {
    int fd = *(int *)arg, r;
    struct midi_note n;
    while ((r = midi_next(fd, &n)) >= 0) {
        if (!r) continue;
        double t = now();
        pthread_mutex_lock(&mu);
        last_hit = n; hit_at = t; waiting_hits++;
        pthread_cond_signal(&cv);
        pthread_mutex_unlock(&mu);
    }
    pthread_mutex_lock(&mu); midi_dead = 1; pthread_cond_signal(&cv); pthread_mutex_unlock(&mu);
    return 0;
}

struct reel { struct surface f[MAXFRAMES]; int n; };
static int keep(struct film *f, void *ctx) {
    struct reel *r = ctx;
    if (stop) return 1;
    if (r->n == MAXFRAMES) { fprintf(stderr, "film is longer than %d frames\n", MAXFRAMES); return -1; }
    uint8_t *p = malloc((size_t)f->w * f->h * 3 / 2);
    if (!p) { perror("malloc"); return -1; }
    struct surface *s = &r->f[r->n++];
    *s = (struct surface){.pitch = f->w, .y = p, .uv = p + (size_t)f->w * f->h};
    film_copy(f, s);
    return 0;
}

static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "tap")) {
        for (int i = 0, n = atoi(argv[2]); i < n; i++) {
            if (midi_tap("MPC Tube", 36 + (i * 7) % 4, 100)) return 1;
            usleep(atoi(argv[3]) * 1000);
        }
        return 0;
    }
    int show = argc == 7 && !strcmp(argv[1], "show");
    if (!show && !(argc == 7 && !strcmp(argv[1], "dry"))) { fprintf(stderr, "usage: mpctube-pads dry|show PID WAIT PLAY FILE SCENES | tap COUNT GAP_MS\n"); return 2; }
    int pid = atoi(argv[2]), wait_s = atoi(argv[3]), play_s = atoi(argv[4]), scenes = atoi(argv[6]);
    if (pid <= 1 || wait_s < 1 || wait_s > 900 || play_s < 1 || play_s > 900 || scenes < 1 || scenes > 128) { fprintf(stderr, "bad numbers\n"); return 2; }

    cpu_set_t set;
    CPU_ZERO(&set);
    for (int c = 0; c < 3; c++) CPU_SET(c, &set); /* the MPC keeps MIDI and audio on 3-7 */
    if (sched_setaffinity(0, sizeof set, &set)) perror("sched_setaffinity");
    struct sigaction sa = {.sa_handler = on_sig};
    sigaction(SIGINT, &sa, 0); sigaction(SIGTERM, &sa, 0); sigaction(SIGHUP, &sa, 0); sigaction(SIGPIPE, &sa, 0);

    struct display d;
    if (display_open(&d, pid)) return 1;
    struct surface buf[2];
    if (display_surface(&d, &buf[0]) || display_surface(&d, &buf[1])) return 1;
    struct film f;
    static struct reel reel;
    if (film_open(&f, argv[5], d.w, d.h) || film_pass(&f, keep, &reel)) return 1;
    int len = reel.n / scenes;
    if (!len) { fprintf(stderr, "film too short for %d scenes\n", scenes); return 1; }

    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&cv, &ca);
    int seq = midi_open("MPC Tube", "MIDI In");
    if (seq < 0) return 1;
    pthread_t th;
    if (pthread_create(&th, 0, midi_thread, &seq)) { fprintf(stderr, "can't start the MIDI thread\n"); return 1; }
    fprintf(stderr, "%s: ready. %d frames in %d scenes of %.1f s. MIDI device: MPC Tube MIDI In\n", argv[1], reel.n, scenes, len * f.frame_ms / 1e3);

    int map[128], known = 0, rc = 0, scene = -1, k = -1, back = 0;
    memset(map, -1, sizeof map);
    static double lat[MAXHITS];
    int hits = 0, drawn = 0, overtaken = 0, frames = 0, dropped = 0, redraws = 0, fresh = 0;
    double t0 = 0, struck = 0, slowest = 0, end = now() + wait_s * 1e3;
    while (!stop && !rc && now() < end) {
        pthread_mutex_lock(&mu);
        if (!waiting_hits && !midi_dead) {
            double until = scene < 0 ? now() + 100 : t0 + (k + 1) * f.frame_ms;
            struct timespec ts = {.tv_sec = (time_t)(until / 1e3)};
            ts.tv_nsec = (long)((until - ts.tv_sec * 1e3) * 1e6);
            pthread_cond_timedwait(&cv, &mu, &ts);
        }
        int got = waiting_hits;
        struct midi_note n = last_hit;
        double at = hit_at;
        waiting_hits = 0;
        int dead = midi_dead;
        pthread_mutex_unlock(&mu);
        if (dead) { rc = 1; break; }
        if (kill(pid, 0) && errno == ESRCH) { fprintf(stderr, "MPC app is gone\n"); rc = 1; break; }

        if (got) {
            if (!hits) { end = now() + play_s * 1e3; fprintf(stderr, "first hit, running for %d s\n", play_s); }
            hits += got;
            overtaken += got - 1; /* landed during one screen update: only the newest shows */
            if (map[n.note] < 0) {
                map[n.note] = known++ % scenes;
                fprintf(stderr, "note %d (channel %d, velocity %d) plays scene %d\n", n.note, n.channel + 1, n.velocity, map[n.note] + 1);
            }
            scene = map[n.note]; t0 = now(); k = -1; struck = at; fresh = 1;
        }
        if (scene < 0) continue;
        int want = (int)((now() - t0) / f.frame_ms);
        if (want >= len) {
            if (show && display_hide(&d)) rc = 1;
            scene = -1;
            continue;
        }
        if (want <= k) continue;
        dropped += want - k - 1;
        k = want;
        const struct surface *src = &reel.f[scene * len + k];
        struct surface *b = &buf[back];
        for (uint32_t y = 0; y < d.h; y++) memcpy(b->y + (size_t)y * b->pitch, src->y + (size_t)y * src->pitch, d.w);
        for (uint32_t y = 0; y < d.h / 2; y++) memcpy(b->uv + (size_t)y * b->pitch, src->uv + (size_t)y * src->pitch, d.w);
        double u = now();
        if (show && display_show(&d, b)) { rc = 1; break; }
        u = now() - u;
        if (u > slowest) slowest = u;
        if (u > SLOW_MS) { fprintf(stderr, "update took %.0f ms, stopping\n", u); rc = 1; }
        back ^= 1;
        frames++;
        if (fresh) { if (drawn < MAXHITS) lat[drawn++] = now() - struck; fresh = 0; }
        redraws += display_mpc_redrew(&d);
    }
    display_close(&d); /* screen first */
    close(seq);
    if (stop) { fprintf(stderr, "stopped early\n"); rc = 1; }
    fprintf(stderr, "%d hits on %d notes, %d overtaken by a newer hit | %d frames shown, %d dropped | slowest update %.1f ms | MPC redraws seen %d\n", hits, known, overtaken, frames, dropped, slowest, redraws);
    if (drawn) {
        qsort(lat, drawn, sizeof *lat, by_size);
        double sum = 0; int in = 0;
        for (int i = 0; i < drawn; i++) { sum += lat[i]; in += lat[i] <= 36; }
        fprintf(stderr, "note received to picture on screen: average %.1f, middle %.1f, 95%% within %.1f, worst %.1f ms | %d of %d within 36 ms\n",
                sum / drawn, lat[drawn / 2], lat[(int)((drawn - 1) * .95)], lat[drawn - 1], in, drawn);
    }
    return rc;
}

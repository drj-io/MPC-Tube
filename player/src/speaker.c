/* speaker.c: keeps the plugin's sound ring full.
 *
 * The plugin plays whatever is in the ring and does nothing else, so everything that costs time happens here. This runs
 * on a thread of its own because painting a picture can hold the main loop up for twenty milliseconds, and the ring
 * must never run dry in that time.
 *
 * Where a voice has got to in its clip is worked out from the ring's own frame count, never from the clock. The ring is
 * emptied at exactly the rate the MPC plays it, so sound worked out this way cannot drift away from what is heard, and
 * the picture can be hung off the same count later.
 *
 * The ring is kept only TUBE_SOUND_AHEAD ms ahead. It has to cover a stall, but everything already in it has to be
 * played before a new hit can be heard, so it is kept short on purpose.
 *
 * Copies are read through handles of this thread's own (dup), so the main loop may drop a voice and close its files
 * whenever it likes. The mutex here is only ever held for a few instructions and never across a read. */
#define _GNU_SOURCE
#include "speaker.h"
#include "ready.h"
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CHUNK 8192u               /* sound frames held in memory per voice, so reading the drive is rare */

struct sounding {
    int fd;                       /* our own handle on the copy, or -1 */
    uint64_t at;                  /* where its sound starts in the file */
    uint32_t frames;              /* how much sound it has */
    uint32_t from;                /* the ring frame this voice started on */
    double first;                 /* its first sound frame: what Start trims to */
    double last;                  /* one past its last, for a loop and for the end */
    double step;                  /* clip sound frames per ring frame: speed, and 48 kHz against the MPC's rate */
    int loop;                     /* it goes round rather than stopping */
    uint32_t serial;              /* tells one use of a voice from the next */
};

static struct tube_link *L;
static pthread_t thread;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static int running, stop;
static struct sounding want[2];   /* what the main loop last said. Guarded by mu */
static int fresh;                 /* want[] has something new in it */
static struct sounding have[2];   /* what this thread is playing. Only this thread touches it */
static int16_t *chunk[2];         /* CHUNK frames of each, interleaved stereo */
static uint32_t chunk_at[2];      /* the first frame in chunk[i] */
static uint32_t chunk_n[2];       /* how many frames are really there */

static void forget(struct sounding *s) { if (s->fd >= 0) close(s->fd); s->fd = -1; s->frames = 0; }

/* Picks up anything the main loop left for us, and lets go of what it replaces. */
static void adopt(void) {
    struct sounding fetched[2];
    pthread_mutex_lock(&mu);
    if (!fresh) { pthread_mutex_unlock(&mu); return; }
    memcpy(fetched, want, sizeof fetched);
    memset(want, 0, sizeof want);
    for (int i = 0; i < 2; i++) want[i].fd = -1;
    fresh = 0;
    pthread_mutex_unlock(&mu);
    for (int i = 0; i < 2; i++) {
        const int same = have[i].fd >= 0 && fetched[i].fd >= 0 && fetched[i].serial == have[i].serial;
        if (same) {                      /* the same voice with new settings: it carries on from where it is */
            close(fetched[i].fd);
            fetched[i].fd = have[i].fd;
            fetched[i].from = have[i].from;
        } else {
            if (have[i].fd >= 0) forget(&have[i]);
            chunk_n[i] = 0; chunk_at[i] = 0;
        }
        have[i] = fetched[i];
    }
}

/* One sound frame of a voice, left and right, with the two nearest frames mixed as a sampler would. */
static void pick(int i, double at, float *l, float *r) {
    *l = *r = 0;
    struct sounding *s = &have[i];
    if (s->fd < 0 || !s->frames || at < 0) return;
    uint32_t k = (uint32_t)at;
    if (k + 1 >= s->frames) return;
    if (!chunk_n[i] || k < chunk_at[i] || k + 1 >= chunk_at[i] + chunk_n[i]) {   /* fetch the part of the clip we are in */
        uint32_t want_at = k > 2 ? k - 2 : 0, n = s->frames - want_at < CHUNK ? s->frames - want_at : CHUNK;
        ssize_t got = pread(s->fd, chunk[i], (size_t)n * 4, (off_t)(s->at + (uint64_t)want_at * 4));
        if (got <= 0) { chunk_n[i] = 0; return; }
        chunk_at[i] = want_at;
        chunk_n[i] = (uint32_t)got / 4;
        if (k + 1 >= chunk_at[i] + chunk_n[i]) return;
    }
    const int16_t *a = &chunk[i][(k - chunk_at[i]) * 2];
    const double f = at - k;
    *l = (float)((a[0] + (a[2] - a[0]) * f) / 32768.0);
    *r = (float)((a[1] + (a[3] - a[1]) * f) / 32768.0);
}

/* Fills ring frames `from` up to `to`. */
static void render(uint32_t from, uint32_t to) {
    for (uint32_t f = from; f != to; f++) {
        float l = 0, r = 0;
        for (int i = 0; i < 2; i++) {
            struct sounding *s = &have[i];
            if (s->fd < 0 || !s->frames) continue;
            double at = s->first + (double)(int32_t)(f - s->from) * s->step;
            if (at >= s->last) {
                if (!s->loop || s->last <= s->first + 1) { forget(s); continue; }
                at = s->first + fmod(at - s->first, s->last - s->first);
            }
            float a = 0, b = 0;
            pick(i, at, &a, &b);
            l += a; r += b;
        }
        float *o = &L->sound[(f & (TUBE_SOUND - 1u)) * 2];
        o[0] = l > 1.f ? 1.f : l < -1.f ? -1.f : l;   /* two clips at once can go over, and a hard edge is better than a wrap */
        o[1] = r > 1.f ? 1.f : r < -1.f ? -1.f : r;
    }
}

static void *work(void *unused) {
    (void)unused;
    while (!__atomic_load_n(&stop, __ATOMIC_RELAXED)) {
        const uint32_t rate = tube_get(&L->rate);
        if (rate >= 8000 && rate <= 384000) {
            adopt();
            const uint32_t ahead = rate / 1000u * TUBE_SOUND_AHEAD;
            const uint32_t taken = tube_get(&L->taken);
            uint32_t filled = tube_get(&L->filled);
            if (filled - taken > TUBE_SOUND) filled = taken;             /* the plugin restarted: start again from where it is */
            if (filled - taken < ahead) {
                const uint32_t to = taken + ahead;
                render(filled, to);
                tube_set(&L->filled, to);
            }
        }
        nanosleep(&(struct timespec){.tv_nsec = 2000000}, 0);
    }
    return 0;
}

int speaker_open(struct tube_link *link) {
    L = link;
    for (int i = 0; i < 2; i++) { want[i].fd = have[i].fd = -1; chunk[i] = malloc(CHUNK * 4); if (!chunk[i]) { fprintf(stderr, "no memory for sound\n"); return -1; } }
    if (pthread_create(&thread, 0, work, 0)) { fprintf(stderr, "can't start the sound: %s\n", strerror(errno)); return -1; }
    running = 1;
    return 0;
}

void speaker_close(void) {
    if (running) { __atomic_store_n(&stop, 1, __ATOMIC_RELAXED); pthread_join(thread, 0); running = 0; }
    for (int i = 0; i < 2; i++) { forget(&have[i]); forget(&want[i]); free(chunk[i]); chunk[i] = 0; }
}

unsigned speaker_starved(void) { return L ? tube_get(&L->starved) : 0u; }

/* Works out what a voice sounds like, for the thread to pick up. Everything expensive (the dup) happens before the lock. */
static void describe(struct sounding *to, const struct voice *v, uint32_t rate, uint32_t now) {
    memset(to, 0, sizeof *to);
    to->fd = -1;
    if (!v || !v->cue.reel || !v->cue.ready || !v->cue.ready->head.sound_frames || v->still) return;
    if (v->cue.backwards || v->cue.bounce) return;   /* sound only goes forwards: see the notes in docs/roadmap.md */
    const struct ready_head *h = &v->cue.ready->head;
    const double ms_per = h->frame_ms, per_ms = READY_RATE / 1000.0;
    to->first = v->cue.in * ms_per * per_ms;
    to->last = v->cue.out * ms_per * per_ms;
    if (to->last > h->sound_frames) to->last = h->sound_frames;
    if (to->last <= to->first) return;
    to->step = (double)READY_RATE / (double)rate * (v->cue.speed > 0 ? v->cue.speed : 1);
    to->loop = v->style == TUBE_AFTER_LOOP;   /* the settled one: it takes the page's default into account */
    to->at = h->sound;
    to->frames = h->sound_frames;
    to->from = now;
    to->serial = v->serial;
    to->fd = dup(v->cue.ready->fd);
}

void speaker_voices(const struct voice *a, const struct voice *b) {
    if (!L) return;
    const uint32_t rate = tube_get(&L->rate);
    if (rate < 8000 || rate > 384000) return;
    const uint32_t now = tube_get(&L->filled);   /* a voice starts from the next sound the plugin has not heard yet */
    struct sounding made[2];
    describe(&made[0], a, rate, now);
    describe(&made[1], b, rate, now);
    pthread_mutex_lock(&mu);
    for (int i = 0; i < 2; i++) if (fresh && want[i].fd >= 0) close(want[i].fd);   /* never picked up: ours to close */
    memcpy(want, made, sizeof want);
    fresh = 1;
    pthread_mutex_unlock(&mu);
}

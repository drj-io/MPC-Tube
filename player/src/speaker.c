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
 * The ring is kept TUBE_SOUND_AHEAD ms ahead, which is the whole budget for a stall between two passes of this thread.
 * Depth would normally cost latency, because everything already in the ring has to play before a new hit could be heard.
 * It does not here: a hit is written *over* the part of the ring the plugin has not played yet, from the splice point
 * (see tube_splice), so the ring can be as deep as a stall needs without a hit waiting behind it.
 *
 * Sound runs whichever way the pictures do. Nothing is decoded backwards to manage it: a ready copy holds plain
 * interleaved samples, so a voice going the other way is a step of its own sign through the same file (see at_of).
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

#define CHUNK 32768u              /* sound frames held in memory per voice, so reading the drive is rare. 128 KB each */
#define CHUNK_SPARE (CHUNK / 4u)  /* how much of it sits the way the voice has come from: a recut goes back over sound
                                   * already written, and should find it in memory rather than ask the drive again */

enum { WAY_ON, WAY_BACK, WAY_BOUNCE };   /* which way a voice runs: the same three the pictures have */

struct sounding {
    int fd;                       /* our own handle on the copy, or -1 */
    uint64_t at;                  /* where its sound starts in the file */
    uint32_t frames;              /* how much sound it has */
    uint32_t from;                /* the ring frame this voice started on */
    double first;                 /* how far it had already run when the ring reached `from`, in sound frames: 0 for a
                                   * hit, more for a voice whose settings changed while it played */
    double begin;                 /* where Start trims to */
    double span;                  /* the trim itself, in sound frames: `begin` up to the end of its last picture */
    double round;                 /* one time round, in sound frames run: `span`, or a bounce's there and back */
    double loop_begin, loop_span, loop_round; /* the same three for every time round after the first one, which Loop
                                   * length shortens to a piece at the trim's end. The same as the three above when it
                                   * is the whole trim */
    int turn_in;                  /* a bounce over a shorter piece: forwards to the trim's end, then there and back
                                   * over the piece, so the first time through is one way only (turns_in in voice.c) */
    double step;                  /* clip sound frames per ring frame: speed, and 48 kHz against the MPC's rate */
    float gain;                   /* the pad's own Sound setting, 0 to 1 */
    int way;                      /* WAY_...: the way its pictures run, which its sound follows */
    int loop;                     /* it goes round rather than stopping */
    uint32_t serial;              /* tells one use of a voice from the next */
};

/* Where in the clip a voice is after running `p` sound frames, and which way it is going, or below zero once it is
 * over. The sound follows the pictures rather than the file: Backwards reads the trim from its end, and Bounce runs
 * there and back over the round the pictures use -- twice the trim, less a picture at each end, because a bounce shows
 * neither end twice (round_of in voice.c). So the turn of a bounce stops one picture short of the trim's end. That
 * keeps the sound unbroken and its pitch exact, and the price is a thirty-third of a second of the clip that a bounce
 * never reaches. Everything here is of the voice's own making, so nothing has to be read to work it out. */
static double at_of(const struct sounding *s, double p, int *rev) {
    *rev = 0;
    if (s->round <= 0) return -1;
    double begin = s->begin, span = s->span, round = s->round;
    int over = 0;
    if (p >= round) {   /* past the first time through: every one after that is Loop length's piece at the end */
        if (!s->loop || s->loop_round <= 0) return -1;
        p = fmod(p - round, s->loop_round);
        begin = s->loop_begin; span = s->loop_span; round = s->loop_round;
        over = 1;
    }
    if (s->way == WAY_BACK) { *rev = 1; return begin + span - p; }
    if (s->way == WAY_BOUNCE && s->turn_in) {   /* forwards to the trim's end, then back and forth over the piece */
        if (!over) return begin + p;
        if (p <= round / 2) { *rev = 1; return begin + span - p; }
        return begin + span - round + p;
    }
    if (s->way == WAY_BOUNCE && p > round / 2) { *rev = 1; return begin + round - p; }
    return begin + p;
}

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
/* What the main loop may ask about: the serial above a ring frame, in one word so the pair is never torn. 0 means that
 * slot makes no sound. Written here, read anywhere. */
static uint64_t sounding[2];
static int quiet = 1;             /* the plugin is not emptying the ring, so there is no clock to offer */

/* The ring frame published is not where the voice was handed to us but where it would have begun had it played from its
 * trim all the way at the speed it has now. The main loop reads the gap from `taken` as how long the clip has been
 * running, so a voice whose settings changed while it played keeps its place instead of starting over. For a voice that
 * has just started the two are the same. */
static void telling(int i) {
    const struct sounding *s = &have[i];
    if (s->fd < 0 || !s->frames || s->step <= 0) { __atomic_store_n(&sounding[i], 0, __ATOMIC_RELAXED); return; }   /* step is 0 for a silent slot: no clock, and nothing to divide by */
    const uint32_t began = s->from - (uint32_t)(int32_t)llround(s->first / s->step);
    __atomic_store_n(&sounding[i], ((uint64_t)s->serial << 32) | began, __ATOMIC_RELAXED);
}

static void forget(struct sounding *s) { if (s->fd >= 0) close(s->fd); s->fd = -1; s->frames = 0; }

/* Picks up anything the main loop left for us, and lets go of what it replaces. 1 if there was something: what the ring
 * already holds is then out of date, and the part of it still to be played has to be written again. */
static int adopt(void) {
    struct sounding fetched[2];
    pthread_mutex_lock(&mu);
    if (!fresh) { pthread_mutex_unlock(&mu); return 0; }
    memcpy(fetched, want, sizeof fetched);
    memset(want, 0, sizeof want);
    for (int i = 0; i < 2; i++) want[i].fd = -1;
    fresh = 0;
    pthread_mutex_unlock(&mu);
    for (int i = 0; i < 2; i++) {
        const int same = have[i].fd >= 0 && fetched[i].fd >= 0 && fetched[i].serial == have[i].serial;
        if (same) {                      /* the same copy: keep the handle we have rather than swapping two of the same */
            close(fetched[i].fd);
            fetched[i].fd = have[i].fd;
        } else {
            if (have[i].fd >= 0) forget(&have[i]);
            chunk_n[i] = 0; chunk_at[i] = 0;
        }
        have[i] = fetched[i];
        telling(i);
    }
    return 1;
}

/* One sound frame of a voice, left and right, with the two nearest frames mixed as a sampler would. `rev` says it is
 * running backwards just now, so the window is laid out behind it instead of ahead. */
static void pick(int i, double at, int rev, float *l, float *r) {
    *l = *r = 0;
    struct sounding *s = &have[i];
    if (s->fd < 0 || !s->frames || at < 0) return;
    uint32_t k = (uint32_t)at;
    if (k + 1 >= s->frames) return;
    if (!chunk_n[i] || k < chunk_at[i] || k + 1 >= chunk_at[i] + chunk_n[i]) {   /* fetch the part of the clip we are in */
        const uint32_t back = rev ? CHUNK - CHUNK_SPARE : CHUNK_SPARE;   /* most of it the way it is headed, either way */
        uint32_t want_at = k > back ? k - back : 0, n = s->frames - want_at < CHUNK ? s->frames - want_at : CHUNK;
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
            const double p = s->first + (double)(int32_t)(f - s->from) * s->step;
            if (p < 0) continue;          /* this ring frame is from before the voice started */
            int rev = 0;
            const double at = at_of(s, p, &rev);
            if (at < 0) { forget(s); telling(i); continue; }
            if (s->gain <= 0) continue;   /* turned down to nothing: it keeps its place but nothing is read, so a clip
                                           * turned back up carries on where it would have been */
            float a = 0, b = 0;
            pick(i, at, rev, &a, &b);
            l += a * s->gain; r += b * s->gain;
        }
        float *o = &L->sound[(f & (TUBE_SOUND - 1u)) * 2];
        o[0] = l > 1.f ? 1.f : l < -1.f ? -1.f : l;   /* two clips at once can go over, and a hard edge is better than a wrap */
        o[1] = r > 1.f ? 1.f : r < -1.f ? -1.f : r;
    }
}

#define QUIET_AFTER 100           /* loops of the ring not moving, at 2 ms each, before we stop offering a clock */
static void *work(void *unused) {
    (void)unused;
    uint32_t was_taken = 0;
    int watched = 0, still_for = QUIET_AFTER;   /* until the ring is seen to move, there is no clock */
    while (!__atomic_load_n(&stop, __ATOMIC_RELAXED)) {
        const uint32_t rate = tube_get(&L->rate);
        if (rate >= 8000 && rate <= 384000) {
            const int recut = adopt();
            const uint32_t ahead = rate / 1000u * TUBE_SOUND_AHEAD;
            const uint32_t taken = tube_get(&L->taken);
            /* Is the plugin really playing? If it stops calling us, a picture hung off the ring would stop with it. */
            if (!watched) { was_taken = taken; watched = 1; }
            else if (taken != was_taken) { was_taken = taken; still_for = 0; }
            else if (still_for < QUIET_AFTER) still_for++;
            __atomic_store_n(&quiet, still_for >= QUIET_AFTER, __ATOMIC_RELAXED);
            uint32_t filled = tube_get(&L->filled);
            if (filled - taken > TUBE_SOUND) filled = taken;             /* the plugin restarted: start again from where it is */
            uint32_t from = filled, to = taken + ahead;
            if (recut) {
                /* A voice started, stopped or had its settings changed, so what is written past the splice point is the
                 * old mix. Write it again from there rather than let the new one queue up behind all of it. */
                const uint32_t at = tube_splice(L, rate);
                if ((int32_t)(at - filled) < 0) from = at;
                if ((int32_t)(to - filled) < 0) to = filled;             /* never leave a tail of the old mix past the new */
            }
            if ((int32_t)(to - from) > 0) {
                render(from, to);
                /* Only ever forwards: the plugin reads `filled` as how much there is to play, and a step back would
                 * read as the stage having restarted and go quiet. Rewriting happens underneath it, not by moving it. */
                if ((int32_t)(to - tube_get(&L->filled)) > 0) tube_set(&L->filled, to);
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
    for (int i = 0; i < 2; i++) { forget(&have[i]); telling(i); forget(&want[i]); free(chunk[i]); chunk[i] = 0; }
}

/* How long this voice's clip has been running, in wall milliseconds at the speed it has now, counted from the ring
 * rather than the clock. Below zero for the first few milliseconds, while the sound is still only written, not heard. */
int speaker_elapsed(uint32_t serial, double *ms) {
    if (!L || !serial || __atomic_load_n(&quiet, __ATOMIC_RELAXED)) return 0;
    const uint32_t rate = tube_get(&L->rate);
    if (rate < 8000 || rate > 384000) return 0;
    for (int i = 0; i < 2; i++) {
        const uint64_t s = __atomic_load_n(&sounding[i], __ATOMIC_RELAXED);
        if (!s || (uint32_t)(s >> 32) != serial) continue;
        *ms = (double)(int32_t)(tube_get(&L->taken) - (uint32_t)s) * 1000.0 / rate;
        return 1;
    }
    return 0;
}

unsigned speaker_starved(void) { return L ? tube_get(&L->starved) : 0u; }

/* Works out what a voice sounds like, for the thread to pick up. Everything expensive (the dup) happens before the lock. */
static void describe(struct sounding *to, const struct voice *v, uint32_t rate, uint32_t now, double at, double ahead_ms) {
    memset(to, 0, sizeof *to);
    to->fd = -1;
    if (!v || !v->cue.reel || !v->cue.ready || !v->cue.ready->head.sound_frames || v->still) return;
    const struct ready_head *h = &v->cue.ready->head;
    const double per_ms = READY_RATE / 1000.0, pic = h->frame_ms * per_ms;   /* pic: one picture, in sound frames */
    const long n = (long)v->cue.out - (long)v->cue.in;
    if (n < 1 || pic <= 0) return;
    to->begin = v->cue.in * pic;
    to->span = n * pic;
    if (to->begin >= h->sound_frames) return;   /* the trim starts past the end of the sound: nothing to play */
    /* A bounce of a single picture has nowhere to go and runs like Forward, the same way the pictures do. The round is
     * worked out from the pictures, not from how much sound there is, so a clip whose sound stops early still goes
     * round with its pictures rather than ahead of them. Past the end of the sound, `pick` finds nothing and is quiet. */
    to->way = v->cue.backwards ? WAY_BACK : v->cue.bounce && n > 1 ? WAY_BOUNCE : WAY_ON;
    to->turn_in = to->way == WAY_BOUNCE && v->cue.loop_in != v->cue.in;
    to->round = to->way == WAY_BOUNCE && !to->turn_in ? 2 * (to->span - pic) : to->span;
    /* Loop length: the piece that every time round after the first one plays. It sits at the end of what you hear, so
     * backwards it is the trim's own start -- the loop carries on from where the first time through left off, rather
     * than jumping to the other end. Too short to bounce over, and the whole trim goes round instead, which is what a
     * loop of one picture did before it existed. */
    const long nl = (long)v->cue.out - (long)v->cue.loop_in;
    to->loop_begin = to->way == WAY_BACK ? to->begin : v->cue.loop_in * pic;
    to->loop_span = nl * pic;
    to->loop_round = to->way == WAY_BOUNCE ? 2 * (to->loop_span - pic) : to->loop_span;
    if (nl < 1 || to->loop_round <= 0) { to->loop_begin = to->begin; to->loop_span = to->span; to->loop_round = to->round; to->turn_in = 0; }
    /* How far it will have run by the time the plugin reaches the ring frame we start writing at. A voice that has just
     * started has run nothing; one whose settings changed while it played carries on instead of jumping back. */
    double on = (at - v->t0 + ahead_ms) * v->cue.speed;
    if (on < 0) on = 0;
    to->first = on * per_ms;
    if (to->first >= to->round) {   /* past its end already: only a loop has anywhere to go, and only round its own piece */
        if (v->style != TUBE_AFTER_LOOP) return;
        to->first = to->round + fmod(to->first - to->round, to->loop_round);
    }
    to->step = (double)READY_RATE / (double)rate * (v->cue.speed > 0 ? v->cue.speed : 1);
    to->gain = (float)(v->cue.sound > 100 ? 100 : v->cue.sound) / 100.f;
    to->loop = v->style == TUBE_AFTER_LOOP;   /* the settled one: it takes the page's default into account */
    to->at = h->sound;
    to->frames = h->sound_frames;
    to->from = now;
    to->serial = v->serial;
    to->fd = dup(v->cue.ready->fd);
}

void speaker_voices(const struct voice *a, const struct voice *b, double at) {
    if (!L) return;
    const uint32_t rate = tube_get(&L->rate);
    if (rate < 8000 || rate > 384000) return;
    /* A voice starts at the splice point: as soon after the plugin's next block as the thread can safely write, whatever
     * else the ring is holding past there. Unless the ring is not even that deep yet, in which case its end is as soon
     * as anything can be heard. Read `taken` after, so the gap between the two cannot come out negative. */
    uint32_t now = tube_splice(L, rate);
    const uint32_t filled = tube_get(&L->filled);
    if ((int32_t)(now - filled) > 0) now = filled;
    const uint32_t taken = tube_get(&L->taken);
    uint32_t waiting = now - taken;
    if ((int32_t)waiting < 0 || waiting > TUBE_SOUND) waiting = 0;
    const double ahead_ms = (double)waiting * 1000.0 / rate;   /* this much is still to be heard before any of it */
    struct sounding made[2];
    describe(&made[0], a, rate, now, at, ahead_ms);
    describe(&made[1], b, rate, now, at, ahead_ms);
    pthread_mutex_lock(&mu);
    for (int i = 0; i < 2; i++) if (fresh && want[i].fd >= 0) close(want[i].fd);   /* never picked up: ours to close */
    memcpy(want, made, sizeof want);
    fresh = 1;
    pthread_mutex_unlock(&mu);
}

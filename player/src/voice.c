#define _GNU_SOURCE
#include "voice.h"
#include <math.h>
#include <pthread.h>
#include <string.h>

enum { WORKERS = 2, KEEP = 2 * AHEAD + 4 };
static struct slot { const struct ready *from; uint32_t serial, frame; int state; double due; AVFrame *pic; } keep[KEEP]; /* state: 0 free, 1 wanted, 2 being unpacked, 3 there, 4 failed */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t work = PTHREAD_COND_INITIALIZER, idle = PTHREAD_COND_INITIALIZER;
static uint32_t serials;

static void *unpack(void *x) {
    (void)x;
    struct unpacker u;
    int can = !unpacker_open(&u);
    pthread_mutex_lock(&mu);
    for (;;) {
        struct slot *s = 0;
        for (int i = 0; i < KEEP; i++) if (keep[i].state == 1 && (!s || keep[i].due < s->due)) s = &keep[i];
        if (!s) { pthread_cond_wait(&work, &mu); continue; }
        s->state = 2;
        const struct ready *from = s->from;
        uint32_t frame = s->frame;
        pthread_mutex_unlock(&mu);
        int bad = !can || unpacker_get(&u, from, frame);
        pthread_mutex_lock(&mu);
        if (bad) s->state = 4;
        else { av_frame_unref(s->pic); av_frame_move_ref(s->pic, u.pic); s->state = 3; }
        pthread_cond_broadcast(&idle);
    }
    return 0;
}
int voices_open(void) {
    for (int i = 0; i < KEEP; i++) if (!(keep[i].pic = av_frame_alloc())) return -1;
    for (int i = 0; i < WORKERS; i++) { pthread_t t; if (pthread_create(&t, 0, unpack, 0)) return -1; }
    return 0;
}
void voice_start(struct voice *v, struct cue *c, int note, double t0, int style, int w, int h) {
    voice_stop(v);
    v->cue = *c;
    memset(c, 0, sizeof *c);
    v->note = note; v->t0 = t0; v->style = style; v->still = TUBE_STILL_NO; v->serial = ++serials;
    lens_make(&v->lens, &v->cue.look, v->cue.hue, (int)v->cue.ready->head.w, (int)v->cue.ready->head.h, w, h);
}
void voice_stop(struct voice *v) {
    if (!v->cue.reel) return;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < KEEP; i++) {
        struct slot *s = &keep[i];
        if (!s->state || s->serial != v->serial) continue;
        while (s->state == 2) pthread_cond_wait(&idle, &mu); /* a few ms at most: the file must stay open until it's done */
        av_frame_unref(s->pic);
        s->state = 0;
    }
    pthread_mutex_unlock(&mu);
    library_done(&v->cue);
}
/* one round of n pictures: once through, or there and back without showing either end twice */
static long round_for(long n, int bounce) { return bounce && n > 1 ? 2 * n - 2 : n; }
static long fold(long i, long n) { return i < n ? i : 2 * (n - 1) - i; }   /* there and back */
/* The first time through plays the whole trim. Every time after that plays Loop length's shorter piece, which sits at
 * the end of what you see rather than at a fixed place in the clip: the loop always carries on from where the first
 * time through left off, so backwards it is the pictures nearest the start and forwards those nearest the stop.
 * A bounce over a shorter piece turns round at the trim's end instead of bouncing the whole trim first: it runs
 * forwards to the end, then there and back over the piece. So its first time through is one way only, and every time
 * round after that starts at the piece's own end and runs back, which is where the turn left off. */
static int turns_in(const struct voice *v) { return v->cue.bounce && v->cue.loop_in != v->cue.in; }
static long first_round(const struct voice *v) { return round_for((long)v->cue.out - v->cue.in, v->cue.bounce && !turns_in(v)); }
static long loop_round(const struct voice *v) { return round_for((long)v->cue.out - v->cue.loop_in, v->cue.bounce); }
/* how many times round it has been by picture k, and how far from `in` that picture is */
static long rounds_by(const struct voice *v, long k) {
    const long r0 = first_round(v), rl = loop_round(v);
    return k < r0 ? 0 : rl > 0 ? 1 + (k - r0) / rl : 1;
}
static long place_of(const struct voice *v, long k) {
    const long n0 = (long)v->cue.out - v->cue.in, r0 = first_round(v);
    if (k < r0 || loop_round(v) <= 0) return fold(k % (r0 > 0 ? r0 : 1), n0);
    const long nl = (long)v->cue.out - v->cue.loop_in;
    const long i = fold((k - r0) % loop_round(v), nl);
    /* the piece is the last nl of the pictures run, whichever way they run, so frame_of's turn puts it at the right end */
    return (n0 - nl) + (turns_in(v) ? nl - 1 - i : i);   /* a bounce came in at the piece's end, so it runs back from there */
}
long voice_at(const struct voice *v, double t) {
    long n = v->cue.out - v->cue.in;
    if (v->cue.card) { /* the loading pictures: the one for how far the copy is right now */
        uint32_t s = tube_get(v->cue.card), state = s & 255u;
        long k = state == TUBE_PAD_COPYING ? (long)(s >> 8) : state == TUBE_PAD_QUEUED ? 0 : state == TUBE_PAD_LOOKING || state == TUBE_PAD_READY ? 100 : -1;
        return t - v->t0 > CARD_MS || k < 0 ? -1 : k < n ? k : n - 1;
    }
    if (v->still) {   /* i is counted from the trim's start, whichever way the pictures run, so a marker shows its own picture */
        /* the loop marker is where a repeat begins, which backwards is that many pictures in from the trim's start */
        const long nl = (long)v->cue.out - v->cue.loop_in;
        long i = v->still == TUBE_STILL_START ? 0 : v->still == TUBE_STILL_STOP ? n - 1
               : v->still == TUBE_STILL_LOOP ? (v->cue.backwards ? nl - 1 : (long)v->cue.loop_in - v->cue.in) : n / 2;
        if (i < 0) i = 0; else if (i > n - 1) i = n - 1;
        return v->cue.backwards ? n - 1 - i : i;
    }
    long k = (long)floor((t - v->t0) / v->cue.frame_ms * v->cue.speed + 1e-6);
    if (k < 0) k = 0;
    long round = first_round(v);
    if (k < round || (v->style == TUBE_AFTER_LOOP && !(v->cue.loops && rounds_by(v, k) >= v->cue.loops))) return k;
    if (v->style == TUBE_AFTER_LOOP) return -1; /* it went round as often as it should */
    return v->style != TUBE_AFTER_HOLD ? -1 : round > n ? round : n - 1; /* a bounce ends where it started */
}
static uint32_t frame_of(const struct voice *v, long k) {
    uint32_t i = (uint32_t)place_of(v, k);
    return v->cue.backwards ? v->cue.out - 1 - i : v->cue.in + i;
}
int voice_follow(struct voice *v, struct cue *c, double t, int w, int h) {
    struct cue *o = &v->cue;
    if (c->reel != o->reel) { voice_stop(v); library_done(c); return 0; } /* another video */
    if (c->in == o->in && c->out == o->out && c->loop_in == o->loop_in && c->speed == o->speed && c->backwards == o->backwards && c->bounce == o->bounce) {
        int other = c->hue != o->hue || memcmp(&c->look, &o->look, sizeof c->look) != 0;
        o->look = c->look; o->hue = c->hue; o->loops = c->loops; o->style = c->style; o->layer = c->layer; o->group = c->group; o->seq = c->seq; o->sound = c->sound;
        if (other) lens_make(&v->lens, &o->look, o->hue, (int)o->ready->head.w, (int)o->ready->head.h, w, h);
        library_done(c);
        return other;
    }
    long k = voice_at(v, t), n = (long)c->out - c->in;
    long f = frame_of(v, k < 0 ? 0 : k), i = c->backwards ? (long)c->out - 1 - f : f - (long)c->in;
    if (i < 0 || i >= n) i = 0;
    voice_start(v, c, v->note, t, v->style, w, h);
    v->t0 = t - i * v->cue.frame_ms / v->cue.speed;
    return 1;
}
AVFrame *voice_picture(struct voice *v, double t, long *step) {
    long first = voice_at(v, t);
    AVFrame *found = 0;
    if (first < 0) return 0;
    int skip = v->cue.speed > 1 ? (int)ceil(v->cue.speed) : 1; /* sped up, not every picture is shown */
    pthread_mutex_lock(&mu);
    /* the one due now, or failing that the newest one before it that we still have */
    for (int back = 0; back <= 3 * skip && !found && first - back >= 0; back++) {
        long k = first - back, i = place_of(v, k);
        if (i < HEAD && v->cue.head[i]) found = av_frame_clone(v->cue.head[i]);
        else for (int j = 0; j < KEEP && !found; j++) if (keep[j].state == 3 && keep[j].serial == v->serial && keep[j].frame == frame_of(v, k)) found = av_frame_clone(keep[j].pic);
        if (found) *step = k;
    }
    /* ask for what's coming */
    double each = v->cue.frame_ms / v->cue.speed, screen = 1000 / 57.0;
    if (each < screen) each = screen;
    long want[AHEAD]; int nwant = 0;
    for (int a = 0; a < AHEAD; a++) {
        long k = voice_at(v, t + a * each);
        if (k >= 0 && (!nwant || want[nwant - 1] != k)) want[nwant++] = k;
    }
    int new = 0;
    for (int a = 0; a < nwant; a++) {
        long i = place_of(v, want[a]);
        uint32_t f = frame_of(v, want[a]);
        if (i < HEAD && v->cue.head[i]) continue;
        int have = 0;
        struct slot *spare = 0;
        for (int j = 0; j < KEEP; j++) {
            struct slot *s = &keep[j];
            if (s->state && s->serial == v->serial && s->frame == f) { have = 1; s->due = t + a * each; break; }
            if (s->state == 2) continue;
            int busy = s->state && s->serial != v->serial && s->due > t - 50; /* the other video still needs it */
            if (s->state && s->serial == v->serial) for (int b = 0; b < nwant; b++) busy |= s->frame == frame_of(v, want[b]);
            /* a free one, or else the one that was due longest ago */
            if (!busy && (!spare || (spare->state && (!s->state || s->due < spare->due)))) spare = s;
        }
        if (have || !spare) continue;
        av_frame_unref(spare->pic);
        *spare = (struct slot){.from = v->cue.ready, .serial = v->serial, .frame = f, .state = 1, .due = t + a * each, .pic = spare->pic};
        new = 1;
    }
    if (new) pthread_cond_broadcast(&work);
    pthread_mutex_unlock(&mu);
    return found;
}

/* What the plugin and the stage (the video program) say to each other, through one piece of shared memory. The plugin's
 * audio thread writes notes, taps and pads. The stage reads them, and writes back what the page should say.
 * Nobody ever waits for the other. C and C++. */
#pragma once
#include "look.h"
#include <math.h>
#include <stdint.h>
#include <string.h>

#define TUBE_MAGIC 0x45425554u /* "TUBE" */
#define TUBE_VERSION 17u
#define TUBE_NOTES 128
#define TUBE_RING 64u          /* a power of two */
#define TUBE_SOUND 32768u      /* sound frames the ring holds, a power of two. Two thirds of a second */
#define TUBE_SOUND_AHEAD 120   /* ms the stage keeps ready in it: the whole budget for a stall between its passes */
#define TUBE_SOUND_SPLICE 3    /* ms past the plugin's next block, on top of two of them, where a new hit is written in */
#define TUBE_PATH 512
#define TUBE_ROWS 8            /* videos or folders you see at once in the list */
#define TUBE_DEMO "demo:"      /* a path that starts with this is a file in the plugin's own Content folder */

/* Where the small preview sits on the MPC's 1280 x 800 screen: x, y, width, height. Bottom left, just above the row of
 * function keys. make_skin.py checks that the frame drawn on our pages is in the same place, and puts the four corner
 * buttons on that frame. */
#define TUBE_PREVIEW 32, 482, 384, 240
/* Which corner it plays in, so it keeps out of the way of whatever the MPC itself is showing. Lower left is the one our
 * own pages draw the frame in; the other three are its mirror image, the same distance from the edges they touch.
 * A spot with 1 in it is on the right, one with 2 in it is in the lower half: see corner() in stage.c. */
enum { TUBE_SPOT_TOP_LEFT = 0, TUBE_SPOT_TOP_RIGHT = 1, TUBE_SPOT_LOW_LEFT = 2, TUBE_SPOT_LOW_RIGHT = 3 };

enum { TUBE_HIT = 1,           /* play this note's video from the top */
       TUBE_HIT_OR_STOP = 2,   /* the same, unless it's up already and freezes at its end: then give the screen back.
                                  Until 0.6.7 this also stopped a loop. Now a loop starts over */
       TUBE_CLEAR = 3,         /* give the screen back. n: how we know STOP was pressed with nothing running.
                                   1 all notes off, 2 the MPC restarted us, 3 back to the start */
       TUBE_OFF = 4,           /* the pad was let go. n: its note */
       TUBE_BROWSE = 5, TUBE_UP = 6, TUBE_USE = 7, /* Change folder (again: cancel), up one folder, use this folder */
       TUBE_ROW = 8,           /* a tap on a row of the list */
       TUBE_SCROLL = 9,        /* n: which video or folder is on the top row */
       TUBE_UNPICK = 10,
       TUBE_SHOW = 14,         /* scroll the list to the video of this pad. n: its note */
       TUBE_HEARD = 12,        /* only while `listen` is set. n: a MIDI message as it arrived, first byte highest */
       TUBE_HIT_LOADING = 13,  /* a hit on a pad whose video is still being prepared. n: its note. Shows how far that is, for a moment */
       TUBE_TRY = 15,          /* the play button of a pad on the page: play it in the preview's place, whatever Video says, instead of what's playing. n: its note */
       TUBE_TRY_STOP = 16,     /* and stop that */
       TUBE_GET = 17,          /* Download from YouTube: open the phone page, or close it */
       TUBE_PEEK = 11 };       /* show one picture of a pad in the preview's place, while its settings change. n: the note, plus TUBE_STILL_... << 16,
                                   plus TUBE_TAKE_OVER if it may show instead of playing videos, which come back afterwards */
#define TUBE_TAKE_OVER (1 << 24)
enum { TUBE_STILL_NO = 0, TUBE_STILL_START = 1, TUBE_STILL_STOP = 2, TUBE_STILL_MIDDLE = 3, TUBE_STILL_LOOP = 4 };
enum { TUBE_VIDEO_OFF = 0, TUBE_VIDEO_FULL = 1, TUBE_VIDEO_PREVIEW = 2 };
enum { TUBE_AFTER_MPC = 0, TUBE_AFTER_LOOP = 1, TUBE_AFTER_HOLD = 2 };
enum { TUBE_STARTING = 0, TUBE_LOADING = 1, TUBE_READY = 2 };
/* What a pad does. PAGE: whatever the setting "Scene Ends" says, as every pad did before 0.3 */
enum { TUBE_STYLE_PAGE = 0, TUBE_STYLE_ONCE = 1, TUBE_STYLE_LOOP = 2, TUBE_STYLE_FREEZE = 3, TUBE_STYLE_HELD = 4 };
/* What a pad does when it is hit. A pad whose job is STOP holds no video: it gives the MPC's screen back, as STOP does.
 * Only the plugin reads this -- it never sends the stage a hit for such a pad, only TUBE_CLEAR. */
enum { TUBE_JOB_VIDEO = 0, TUBE_JOB_STOP = 1 };

/* why the stage stopped (its exit code) */
enum { TUBE_EXIT_OK = 0, TUBE_EXIT_BUSY = 10, TUBE_EXIT_NO_SCREEN = 11, TUBE_EXIT_SCREEN = 12, TUBE_EXIT_MEMORY = 14, TUBE_EXIT_LINK = 15 };

struct tube_event { uint32_t kind, n; uint64_t at_ns; }; /* n: the note, or which row. at_ns: CLOCK_MONOTONIC */

/* One pad: which video, and how. Projects save `how` as it lies in memory with its size in front, so only ever add to
 * its end (and never change what a field means). */
struct tube_how {
    uint32_t in_ms, out_ms;    /* out 0: the end */
    int16_t speed;             /* percent, negative is backwards */
    uint8_t style, layer;      /* layer 1 to 9, the higher one is on top. 0: automatic, which is 5. In the same layer the newest is on top */
    struct look look;
    uint8_t scene;             /* 1 to 4: a built-in scene */
    uint8_t group;             /* mute group: a pad cuts off the others in its group. 0 is none */
    uint8_t was_mode;          /* only 0.5 used it, when a pad could have several videos */
    uint8_t sound;             /* since 0.8: how loud this clip's own sound is, 0 to 100. 0 is silent. Projects older than
                                * that wrote 0 here as padding, so loading one turns every pad up to 100 */
    int16_t hue;               /* since 0.6.7: turns every color, -180 to 180 degrees. Up goes from red to yellow to green */
    uint8_t loops;             /* since 0.6.7: how many times a loop goes round, then it ends like a one-shot. 0: until something stops it */
    uint8_t bounce;            /* since 0.6.7: 1 plays there and back. Speed is above 0 then */
    int16_t tune;              /* since 0.8.1: how far it is tuned, in cents, -2400 to 2400. This is what plays; `speed`
                                * is the same setting as a rounded percent, kept in step. 0 is as filmed */
    uint8_t job;               /* since 0.8.9: TUBE_JOB_... A pad that stops the video has no path. This byte was
                                * padding before, and padding has always been written as 0, so older projects read as
                                * TUBE_JOB_VIDEO. loadExtraState makes sure of it anyway */
    uint32_t loop_ms;          /* since 0.9.0: how long one time round is, measured back from the stop. The first time
                                * through plays the whole trim; every time after that starts at out_ms - loop_ms, which
                                * is the loop's own start. 0: the whole trim, as it was before 0.9.0 */
};
struct tube_pad { struct tube_how how; char path[TUBE_PATH]; }; /* no path: nothing on this pad */
struct tube_shared_pad { uint32_t seq; struct tube_pad pad; };

/* how a pad's video is doing: the state, plus percent << 8 while copying */
enum { TUBE_PAD_NONE = 0, TUBE_PAD_LOOKING = 1, TUBE_PAD_QUEUED = 2, TUBE_PAD_COPYING = 3, TUBE_PAD_READY = 4,
       TUBE_PAD_MISSING = 5, TUBE_PAD_FAILED = 6, TUBE_PAD_FULL = 7 };

enum { TUBE_ROW_EMPTY = 0, TUBE_ROW_DIM = 1, TUBE_ROW_FOLDER = 2, TUBE_ROW_VIDEO = 3, TUBE_ROW_UP = 4 }; /* dim: shown, but a tap does nothing */
enum { TUBE_AT_VIDEOS = 0, TUBE_AT_DRIVES = 1, TUBE_AT_FOLDER = 2, TUBE_AT_GET = 3 }; /* the list shows the videos in use, or while changing folder: the drives, or what's in a folder.
                                   GET, only for the page: the videos, while Download from YouTube is open */
struct tube_row { uint32_t kind, id; char name[64], length[16]; }; /* id: tube_id() of the video, 0 for anything else */
static inline uint32_t tube_id(const char *path) { /* tells one video from another without sending its whole path. Never 0 for a path */
    uint32_t h = 2166136261u;
    if (!path[0]) return 0;
    while (*path) h = (h ^ (uint8_t)*path++) * 16777619u;
    return h ? h : 1u;
}
struct tube_view {             /* what the VIDEOS page shows */
    uint32_t browsing;         /* TUBE_AT_... */
    uint32_t first, total;     /* first: which one is on the top row */
    uint32_t opened;           /* goes up when another folder opens, which starts at the top again */
    int32_t start;             /* where the wheel starts in it: which video or folder, or -1 for the buttons above the list */
    uint32_t jumped;           /* goes up when TUBE_SHOW moved the list: `start` says where the video is */
    int32_t picked;            /* the row waiting for pads, or -1 */
    char where[64];
    struct tube_row row[TUBE_ROWS];
    char folder[TUBE_PATH];    /* the folder in use: the plugin saves it */
    char pick[TUBE_PATH];      /* the video waiting for pads, or nothing */
};

enum { TUBE_FETCH_NONE = 0, TUBE_FETCH_LOOKING = 1, TUBE_FETCH_GETTING = 2, TUBE_FETCH_DONE = 3, TUBE_FETCH_FAILED = 4 }; /* the same numbers as in get.c */
struct tube_fetch {            /* Download from YouTube: the phone page, and the download that runs or just ended */
    uint32_t open;             /* 1 while a phone can send links */
    uint32_t state, percent, waiting; /* state: TUBE_FETCH_... waiting: how many more */
    char address[64];          /* without the http:// */
    char say[64];              /* the video's title, or what went wrong in at most 31 characters */
};

struct tube_link {
    uint32_t magic, version;
    uint32_t head;             /* plugin: events written */
    uint32_t tail;             /* stage: events read */
    uint32_t video, after;     /* plugin: settings */
    uint32_t spot;             /* plugin: which corner the preview plays in, TUBE_SPOT_... */
    uint32_t state;            /* stage: TUBE_STARTING... */
    uint32_t shown;            /* stage: hits that reached the screen */
    uint32_t last_us;          /* stage: how long the last one took */
    uint32_t pads_rev;         /* plugin: goes up after any pad changes */
    uint32_t listen;           /* stage: 1 while the log should show every MIDI message */
    uint32_t folder_seq;       /* plugin: `folder` changed because a project was loaded */
    char folder[TUBE_PATH];
    uint32_t view_seq;         /* stage */
    struct tube_view view;
    uint32_t info[TUBE_NOTES]; /* stage: TUBE_PAD_... */
    uint32_t demo;             /* stage: the same, for the built-in scenes */
    uint32_t length_ms[TUBE_NOTES], frame_us[TUBE_NOTES]; /* stage: the whole video, and one picture of it. 0: not known yet. Close enough while the copy is being made, exact after */
    uint32_t trying;           /* stage: the note TUBE_TRY is playing, plus 1. 0: none */
    uint32_t busy;             /* stage: 1 while pads play videos */
    uint32_t fetch_seq;        /* stage */
    struct tube_fetch fetch;
    /* The sound probe, while /tmp/mpc-tube-probe is there. Measures how long after a hit sound could first come out. */
    uint32_t probe;            /* stage: 1 while the probe is on */
    uint32_t sound_seq;        /* stage: goes up when a voice opens, which is when its sound could start */
    uint64_t sound_hit_ns;     /* stage: at_ns of the hit that voice came from */
    uint32_t gap_seq;          /* plugin: goes up with each gap it measures */
    uint32_t gap_us;           /* plugin: from the hit to the block that could first play it */
    /* The sound. The stage writes it ahead, the plugin plays it a block at a time and does nothing else: no decoding,
     * no files, no waiting. One writer, one reader, and the two counters only ever go up (they wrap together). */
    uint32_t rate;             /* plugin: frames a second the MPC runs at. 0: not known yet, so the stage waits */
    uint32_t block;            /* plugin: sound frames it is given at a time, the largest seen. 0: not known yet */
    uint32_t filled;           /* stage: sound frames written, ever */
    uint32_t taken;            /* plugin: sound frames played, ever */
    uint32_t starved;          /* plugin: blocks that found less than they wanted */
    float sound[TUBE_SOUND * 2];   /* interleaved stereo, left then right */
    struct tube_event ring[TUBE_RING];
    struct tube_shared_pad pads[TUBE_NOTES];
};

static inline uint32_t tube_get(const uint32_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline void tube_set(uint32_t *p, uint32_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

/* The earliest ring frame the stage may write a new hit into and still expect it to be heard. The ring is kept deep, so
 * a stall cannot empty it; but everything in it would otherwise have to play before a new hit could start, which would
 * make that depth into latency. So a hit is not queued behind the ring: it is written over the part the plugin has not
 * played yet, starting as close behind its next block as can be reached safely. Two blocks plus a few milliseconds is
 * the margin -- the plugin takes a whole block at a time, and the stage needs a moment to write. Overtake it anyway and
 * the worst that happens is a few milliseconds of the old mix playing on; nothing goes quiet. */
static inline uint32_t tube_splice(const struct tube_link *l, uint32_t rate) {
    uint32_t block = tube_get(&l->block);
    if (block == 0 || block > rate / 4u) block = rate / 100u;   /* not told yet, or nonsense: assume a roomy 10 ms */
    return tube_get(&l->taken) + 2u * block + rate / 1000u * TUBE_SOUND_SPLICE;
}

/* Bigger things carry a counter: odd while they're being written. One writer, who never waits. A reader copies, and
 * tries again if the counter moved. */
static inline void tube_write(uint32_t *seq, void *to, const void *from, uint32_t size) {
    uint32_t s = __atomic_load_n(seq, __ATOMIC_RELAXED) | 1u; /* | 1: the last writer may have died halfway */
    __atomic_store_n(seq, s, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    memcpy(to, from, size);
    __atomic_store_n(seq, s + 1u, __ATOMIC_RELEASE);
}
/* 1 if `to` is a good copy. *was is the counter it belongs to */
static inline int tube_read(const uint32_t *seq, void *to, const void *from, uint32_t size, uint32_t *was) {
    uint32_t s = tube_get(seq);
    if (s & 1u) return 0;
    memcpy(to, from, size);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (was) *was = s;
    return __atomic_load_n(seq, __ATOMIC_RELAXED) == s;
}

/* one writer, never waits. 0 if the stage has fallen 64 events behind */
static inline int tube_push(struct tube_link *l, uint32_t kind, uint32_t n, uint64_t at_ns) {
    uint32_t h = __atomic_load_n(&l->head, __ATOMIC_RELAXED);
    if (h - tube_get(&l->tail) >= TUBE_RING) return 0;
    struct tube_event *e = &l->ring[h % TUBE_RING];
    e->kind = kind; e->n = n; e->at_ns = at_ns;
    tube_set(&l->head, h + 1);
    return 1;
}
/* one reader, looking without taking: the next tube_pop gets the same event. 0 if there's nothing new */
static inline int tube_peek(struct tube_link *l, struct tube_event *e) {
    uint32_t t = __atomic_load_n(&l->tail, __ATOMIC_RELAXED);
    if (t == tube_get(&l->head)) return 0;
    *e = l->ring[t % TUBE_RING];
    return 1;
}
/* one reader. 0 if there's nothing new */
static inline int tube_pop(struct tube_link *l, struct tube_event *e) {
    uint32_t t = __atomic_load_n(&l->tail, __ATOMIC_RELAXED);
    if (t == tube_get(&l->head)) return 0;
    *e = l->ring[t % TUBE_RING];
    tube_set(&l->tail, t + 1);
    return 1;
}
static inline int tube_after(int style, int page) { /* TUBE_AFTER_... for a pad */
    return style == TUBE_STYLE_ONCE ? TUBE_AFTER_MPC : style == TUBE_STYLE_LOOP || style == TUBE_STYLE_HELD ? TUBE_AFTER_LOOP : style == TUBE_STYLE_FREEZE ? TUBE_AFTER_HOLD : page;
}
/* Speed and Tune are one setting in two units: 25% to 400% is exactly -24 to +24 semitones, so they cover the same
 * ground. Cents are what we keep, because a percent cannot say 10 cents: at 25% one percent is more than half a
 * semitone. The video speeds up and slows down with the tuning, the way a sampler does. */
#define TUBE_TUNE_MAX 2400
static inline double tube_rate(int cents) {   /* cents to a speed multiplier: 0 is 1.0, +1200 is 2.0 */
    return pow(2.0, (double)cents / 1200.0);
}
static inline int tube_cents(double rate) {   /* and back, to the nearest cent */
    const double c = rate > 0 ? 1200.0 * log2(rate) : 0;
    return (int)(c < 0 ? c - .5 : c + .5);
}
static inline int tube_tune_clamp(int cents) { return cents > TUBE_TUNE_MAX ? TUBE_TUNE_MAX : cents < -TUBE_TUNE_MAX ? -TUBE_TUNE_MAX : cents; }
/* The percent that goes with a tuning, for the Speed slider and for what a project saves */
static inline int tube_percent(int cents) {
    const double p = tube_rate(cents) * 100.0;
    return (int)(p + .5);
}

static inline struct tube_how tube_how_plain(void) {
    struct tube_how h;
    memset(&h, 0, sizeof h);
    h.speed = 100;
    h.sound = 100;
    h.look.color = 100; h.look.zoom = 100; h.look.key_amount = 40; h.look.key_soft = 20; h.look.key_low = 20; h.look.key_high = 100; h.look.key_rgb = 0x00ff00;
    h.look.behind = BEHIND_MPC;   /* since 0.8.8: what a pad starts with. behind_rgb stays black, for when it is turned back to a color */
    return h;
}

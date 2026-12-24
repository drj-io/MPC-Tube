/* What the plugin and the stage (the video program) say to each other, through one small piece of shared memory.
 * The plugin's audio thread writes notes; the stage reads them. Nobody ever waits for the other. C and C++. */
#pragma once
#include <stdint.h>

#define TUBE_MAGIC 0x45425554u /* "TUBE" */
#define TUBE_VERSION 1u
#define TUBE_SCENES 4
#define TUBE_RING 64u          /* a power of two */

enum { TUBE_HIT = 1,           /* play a scene from the top */
       TUBE_HIT_OR_STOP = 2,   /* the same, unless it's already looping or holding: then give the screen back */
       TUBE_CLEAR = 3 };       /* give the screen back */
enum { TUBE_AFTER_MPC = 0, TUBE_AFTER_LOOP = 1, TUBE_AFTER_HOLD = 2 };
enum { TUBE_STARTING = 0, TUBE_LOADING = 1, TUBE_READY = 2 };

/* why the stage stopped (its exit code) */
enum { TUBE_EXIT_OK = 0, TUBE_EXIT_BUSY = 10, TUBE_EXIT_NO_SCREEN = 11, TUBE_EXIT_SCREEN = 12, TUBE_EXIT_CLIP = 13, TUBE_EXIT_MEMORY = 14, TUBE_EXIT_LINK = 15 };

struct tube_event { uint32_t kind, scene; uint64_t at_ns; }; /* at_ns: CLOCK_MONOTONIC */
struct tube_link {
    uint32_t magic, version;
    uint32_t head;             /* plugin: events written */
    uint32_t tail;             /* stage: events read */
    uint32_t video, after;     /* plugin: settings */
    uint32_t state;            /* stage: TUBE_STARTING... */
    uint32_t shown;            /* stage: hits that reached the screen */
    uint32_t last_us;          /* stage: how long the last one took */
    uint32_t spare[7];
    struct tube_event ring[TUBE_RING];
};

static inline uint32_t tube_get(const uint32_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline void tube_set(uint32_t *p, uint32_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

/* one writer, never waits. 0 if the stage has fallen 64 events behind */
static inline int tube_push(struct tube_link *l, uint32_t kind, uint32_t scene, uint64_t at_ns) {
    uint32_t h = __atomic_load_n(&l->head, __ATOMIC_RELAXED);
    if (h - tube_get(&l->tail) >= TUBE_RING) return 0;
    struct tube_event *e = &l->ring[h % TUBE_RING];
    e->kind = kind; e->scene = scene; e->at_ns = at_ns;
    tube_set(&l->head, h + 1);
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

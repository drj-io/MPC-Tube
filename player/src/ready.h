/* Ready copies: a video rewritten so any frame can be shown at any moment. See ready.c. */
#pragma once
#include <libavcodec/avcodec.h>
#include <stdint.h>
#include <stdio.h>

#define READY_FPS 30.0            /* at most */
#define READY_PIXELS (1280 * 900) /* about one screenful, so odd shapes don't cost more to play */
#define READY_RATE 48000          /* the sound in a copy: this many frames a second, two channels, interleaved int16 */
#define READY_LONGEST_S 960       /* no copy is longer than this, so a silly `sound_frames` can be spotted */

struct ready_head {               /* the start of the file. Little-endian, like every device we run on */
    char magic[8];                /* "TUBEVID2" */
    uint32_t w, h;                /* already turned the way the MPC draws its screen */
    uint32_t frames, biggest;     /* biggest: bytes in the largest packet */
    double frame_ms;
    uint64_t index;               /* where the index starts: one ready_at per frame */
    uint64_t sound;               /* where the sound starts, after the index. 0: this one is silent */
    uint32_t sound_frames;        /* sound frames there, each two int16. 0: silent */
    uint8_t spare[12];
};
struct ready_at { uint64_t at; uint32_t size, zero; };

struct ready_cost { double read_ms, scale_ms, turn_ms, code_ms, total_ms, sound_ms; long in, out; uint64_t bytes; }; /* for the tests. sound_ms: how much sound went in */

/* Called for every picture, with 0..1. Return nonzero to give up. It may take its time: that's how copying pauses. */
typedef int (*ready_progress)(double done, void *ctx);
/* 0, or -1 with a message on stderr, or 1 if told to give up. `to` only appears once it's complete.
 * screen: quarter turns clockwise this MPC draws its screen with (display_turn). */
int ready_make(const char *from, const char *to, int screen, int threads, ready_progress tell, void *ctx, struct ready_cost *cost);

struct ready { int fd; struct ready_head head; struct ready_at *at; };
int ready_open(struct ready *r, const char *path);
/* The sound of `frames` sound frames starting at `from`, into `to` (frames * 2 int16). Short reads are filled with
 * silence, so the end of a clip and a silent clip both just go quiet. Returns how many frames were really there. */
uint32_t ready_sound(const struct ready *r, uint32_t from, int16_t *to, uint32_t frames);
void ready_close(struct ready *r);

/* One per thread: unpacks single frames. */
struct unpacker { AVCodecContext *dec; AVPacket *pkt; AVFrame *pic; };
int unpacker_open(struct unpacker *u);
int unpacker_get(struct unpacker *u, const struct ready *r, uint32_t frame); /* 0: the picture is in u->pic (planar 4:2:0) */
void unpacker_close(struct unpacker *u);

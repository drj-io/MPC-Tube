/* Checks that a ready copy carries the sound: sound_test VIDEO_WITH_SOUND SILENT_VIDEO VIDEO_WITH_SOUND_BESIDE_IT
 *
 * The third one is a silent video with its sound in a file beside it, the way a download leaves it (see sound.h).
 * Run from plugin/tests/test.sh. */
#include "ready.h"
#include "sound.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int bad;
static void check(int ok, const char *what) { printf("%-5s %s\n", ok ? "ok" : "FAIL", what); bad += !ok; }

/* How loud what came back is, 0 to 1, and how much of it is not silence */
static double loudness(const int16_t *s, uint32_t frames, double *filled) {
    double peak = 0, on = 0;
    for (uint32_t i = 0; i < frames * 2; i++) {
        double v = (s[i] < 0 ? -(double)s[i] : (double)s[i]) / 32768.0;
        if (v > peak) peak = v;
        if (v > .01) on++;
    }
    *filled = frames ? on / (frames * 2) : 0;
    return peak;
}

static int copy_of(const char *from, const char *to, struct ready *r, struct ready_cost *cost) {
    unlink(to);
    if (ready_make(from, to, 0, 2, 0, 0, cost)) { printf("FAIL  couldn't make a copy of %s\n", from); bad++; return -1; }
    if (ready_open(r, to)) { printf("FAIL  couldn't open the copy of %s\n", from); bad++; return -1; }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "sound_test WITH_SOUND SILENT BESIDE OUT_DIR\n"); return 2; }
    char out[1200];
    struct ready r;
    struct ready_cost cost;

    snprintf(out, sizeof out, "%s/with.tube", argv[4]);
    if (!copy_of(argv[1], out, &r, &cost)) {
        const uint32_t want = READY_RATE * 2;   /* the clips are two seconds */
        check(r.head.sound_frames > want * 9 / 10 && r.head.sound_frames < want * 11 / 10, "a video's own sound goes into its copy, about as long as the video");
        check(r.head.sound > r.head.index, "and sits after the pictures and the index");
        int16_t *got = calloc(READY_RATE, 2 * sizeof *got);
        double filled = 0, peak = loudness(got, 0, &filled);
        uint32_t n = ready_sound(&r, READY_RATE / 10, got, READY_RATE / 2);   /* half a second from a tenth in */
        peak = loudness(got, READY_RATE / 2, &filled);
        check(n == READY_RATE / 2, "half a second of it reads back whole");
        printf("      (peak %.3f, filled %.3f, frames %u)\n", peak, filled, r.head.sound_frames);
        check(peak > .1 && filled > .9, "and it is sound, not silence");
        uint32_t past = ready_sound(&r, r.head.sound_frames + 10, got, 256);
        double fill2 = 0;
        check(past == 0 && loudness(got, 256, &fill2) == 0, "reading past the end gives silence, not a surprise");
        uint32_t edge = ready_sound(&r, r.head.sound_frames - 8, got, 256);
        check(edge == 8, "and the last few frames come back with the rest silent");
        free(got);
        ready_close(&r);
    }

    snprintf(out, sizeof out, "%s/silent.tube", argv[4]);
    if (!copy_of(argv[2], out, &r, &cost)) {
        check(r.head.sound_frames == 0 && r.head.sound == 0, "a video with no sound makes a copy that says so");
        int16_t got[64 * 2];
        memset(got, 7, sizeof got);
        double filled = 0;
        check(ready_sound(&r, 0, got, 64) == 0 && loudness(got, 64, &filled) == 0, "and asking it for sound gives silence");
        ready_close(&r);
    }

    snprintf(out, sizeof out, "%s/beside.tube", argv[4]);
    if (!copy_of(argv[3], out, &r, &cost)) {
        const uint32_t want = READY_RATE * 2;
        check(r.head.sound_frames > want * 9 / 10, "a download's sound, in a file beside the video, goes in too");
        int16_t *got = calloc(READY_RATE / 2, 2 * sizeof *got);
        double filled = 0;
        ready_sound(&r, READY_RATE / 10, got, READY_RATE / 2);
        check(loudness(got, READY_RATE / 2, &filled) > .1 && filled > .9, "and it is sound");
        free(got);
        ready_close(&r);
    }

    char beside[1200];
    check(!sound_beside("/a/b/Clip.mp4", beside, sizeof beside) && !strcmp(beside, "/a/b/.Clip.mp4.m4a"), "the sound's name is worked out the same way everywhere");
    check(sound_beside("/a/b/Clip.mp4", beside, 8) == -1, "and a name that doesn't fit is refused");

    printf("sound: %s\n", bad ? "SOMETHING FAILED" : "all good");
    return bad ? 1 : 0;
}

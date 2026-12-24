/* One playing video: which picture is due, and having it unpacked in time. See voice.c. */
#pragma once
#include "library.h"

#define AHEAD 4                   /* pictures unpacked before they're due */
#define CARD_MS 1600              /* how long a hit shows the loading picture */
struct voice {
    struct cue cue;               /* reel == 0: free */
    int note;
    double t0;                    /* when it started, ms */
    int style;                    /* TUBE_AFTER_... */
    int still;                    /* TUBE_STILL_...: not playing, just showing this one picture */
    uint32_t serial;              /* tells one use of this voice from the next */
    struct lens lens;
};
int voices_open(void);                                             /* starts the unpacking threads */
void voice_start(struct voice *v, struct cue *c, int note, double t0, int style, int w, int h); /* takes over c */
void voice_stop(struct voice *v);
/* The pad's settings changed while it plays: carry on from the same picture. Takes over c. 1 if what's on screen has to be drawn again */
int voice_follow(struct voice *v, struct cue *c, double t, int w, int h);
long voice_at(const struct voice *v, double t);                    /* how many pictures after the start, or -1 once it's over */
/* The best unpacked picture for time t, as a new reference to unref after use, or 0 if there's none yet.
 * *step says which one it is, counted like voice_at. Also has the next few unpacked. */
AVFrame *voice_picture(struct voice *v, double t, long *step);

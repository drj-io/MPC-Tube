/* Folders, ready copies and what each pad needs to play. Runs on its own threads, so slow cards never hold up a picture. */
#pragma once
#include "mixer.h"
#include "ready.h"
#include "tube_link.h"

#define HEAD 6                    /* pictures kept unpacked for each pad, so a hit never waits for a drive */

struct reel;                      /* one video file, shared by every pad that plays it */
struct cue {                      /* everything needed to play a pad. Give it back with library_done */
    struct reel *reel;
    const struct ready *ready;
    uint32_t in, out;             /* pictures: from in up to, not including, out */
    uint32_t loop_in;             /* pictures: where every time round after the first one starts. `in` unless Loop length says otherwise */
    double frame_ms, speed;       /* speed: 1 is normal, always positive */
    int backwards, bounce, style; /* bounce: there and back */
    int layer, group;             /* layer: 1 to 9, 0 is automatic. group: the mute group, 0 is none */
    struct look look;
    int hue, loops;               /* loops: how many times it goes round, 0 is endlessly */
    int sound;                    /* how loud its own sound is, 0 to 100. 0 is silent */
    uint32_t seq;                 /* which version of the pad this is: tube_link.pads[].seq */
    const uint32_t *card;         /* set: these are the loading pictures, one for each percent, and this says how far the pad's copy is (tube_link.info) */
    AVFrame *head[HEAD];          /* the first pictures in playing order, or 0 */
};

struct library_setup {
    struct tube_link *link;
    const char *content;          /* the plugin's Content folder, ending in / */
    const char *drives;           /* tests: use these folders as drives, separated by : */
    const char *copies;           /* tests: put ready copies here */
    int turn, screen_w, screen_h;
};
int library_open(const struct library_setup *s);
void library_event(const struct tube_event *e);   /* a tap on the VIDEOS page */
void library_playing(int yes);                    /* copying pauses while a video plays */
int library_browsing(void);                       /* 1 while the list shows the drives or a folder, not the videos */
int library_cue(int note, struct cue *c);         /* 0 if it can be played. c->seq is set either way */
int library_card(int note, struct cue *c);        /* the same for a pad that's still being prepared: the loading pictures. Or the video, if it's ready after all */
void library_done(struct cue *c);
long library_free_mb(void);
const char *library_home(void);                   /* the MPC Tube folder, where the ready copies are too. "" if there's none */

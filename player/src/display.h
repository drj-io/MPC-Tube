/* Shows pictures on a spare display layer of a running MPC. See display.c. */
#pragma once
#include <stdint.h>

struct display {
    int fd;               /* our own connection: owns the picture buffers */
    int mpc;              /* the MPC app's connection, borrowed: only used to switch the layer */
    uint32_t crtc, plane, base, base_fb;
    uint32_t w, h;
    double refresh_ms;
    int lit;
    int dry;              /* a pretend screen in memory, for rehearsals and for tests on a Mac */
    unsigned pipe;        /* which screen output, for asking when it refreshes */
};
struct surface {          /* one NV12 picture, in the direction the MPC draws its screen */
    uint32_t fb, pitch;
    uint8_t *y, *uv;      /* a see-through picture has its pixels at y (32-bit ARGB, colors already multiplied by alpha) and no uv */
    double due;           /* ms since the start of playback */
};

int display_open(struct display *d, int mpc_pid);                 /* 0, or -1 with a message on stderr */
int display_open_dry(struct display *d);                          /* the pretend screen */
double display_next_refresh(struct display *d, double t);         /* when the first refresh after t starts (ms, CLOCK_MONOTONIC) */
int display_surface(struct display *d, struct surface *s);        /* allocate one picture */
int display_surface_clear(struct display *d, struct surface *s);  /* the same, but parts of it can be see-through */
int display_show(struct display *d, const struct surface *s);     /* returns once it's on screen */
struct place { int x, y, w, h; };                                 /* in the direction the MPC draws its screen */
int display_show_at(struct display *d, const struct surface *s, struct place to); /* shrunk into a part of the screen */
int display_hide(struct display *d);                              /* layer off, MPC's screen visible; can show again */
int display_mpc_redrew(struct display *d);                        /* 1 if the MPC swapped its own screen since last asked */
int display_turn(void);                                           /* quarter turns clockwise the MPC draws its screen with: 1 on the XL, 3 on the Live III */
void display_close(struct display *d);                            /* layer off, MPC's screen back */

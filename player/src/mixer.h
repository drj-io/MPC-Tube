/* Puts one or two pictures together, each with its own look, into what goes on the screen. See mixer.c. */
#pragma once
#include "look.h" /* in plugin/src */
#include <stdint.h>

struct pic { int w, h; const uint8_t *y, *u, *v; int sy, suv; };  /* planar 4:2:0, turned the way the MPC draws its screen */

#define LOOK_PLAIN ((struct look){.color = 100, .zoom = 100, .key_amount = 40, .key_soft = 20, .key_low = 20, .key_high = 100, .key_rgb = 0x00ff00})

#define LENS_MAX 4096
/* Resizing along a row, eight pixels at a time: where in the row to load 16 bytes, and which two of them each pixel mixes, and how */
struct across { int ok; int32_t at[LENS_MAX / 8]; uint8_t a[LENS_MAX], b[LENS_MAX], part[LENS_MAX]; };

/* Everything worked out in advance for one picture size and look, so the rows go fast. */
struct lens {
    int sw, sh, plain, straight, keyed, neutral; /* keyed: KEY_... */ /* plain: no recoloring. straight: a 1:1 copy. neutral: the key color is a gray */
    int dark, invert;                            /* no After Dark: no table needed */
    int ky, ku, kv, lo, slope;
    int low, high;                               /* a luma key's range, 16 to 235 */
    uint32_t behind;                             /* the color where nothing covers the screen */
    int x0, x1, y0, y1;                          /* the part of the screen it covers */
    struct across ax, acx;
    uint8_t ly[256], lu[256], lv[256];
    int16_t chroma;
    int turned; int16_t cosine, sine;            /* the hue is turned: how much of each color goes into which, 8192 is all of it, color amount included */
    int32_t xm[4096], ym[4096], cxm[2048], cym[2048]; /* where each screen pixel comes from, 16.16 */
};
struct lens;
void lens_make(struct lens *l, const struct look *k, int hue, int pic_w, int pic_h, int screen_w, int screen_h);
int lens_solid(const struct lens *l, int screen_w, int screen_h); /* covers the whole screen with no holes */

struct layer { struct pic pic; const struct lens *lens; };
enum { OUT_NV12 = 0, OUT_ARGB = 1 };
struct out { int w, h, kind, pitch; uint8_t *y, *uv; };           /* OUT_ARGB: pixels at y, see-through where nothing covers */

/* Rows from..to of the screen (even numbers), so several threads can share a picture. bottom first. behind_rgb < 0: see-through (OUT_ARGB only).
 * outs: how many places the same picture goes to, all of one size. The second one costs next to nothing. */
void mix(const struct out *o, int outs, const struct layer *layers, int n, int64_t behind_rgb, int from, int to);
void rgb_to_yuv(uint32_t rgb, int *y, int *u, int *v);

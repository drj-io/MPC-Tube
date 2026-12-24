/* Works row by row in short buffers that fit the processor's fastest cache. Order: find the pixels (fit, zoom, flip),
 * work out the key from the original colors, recolor, then lay it over what's below.
 *
 * After Dark maps brightness to a color ramp, so it's a table lookup and needs no graphics chip. */
#include "mixer.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define MAXW 4096
static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
void rgb_to_yuv(uint32_t c, int *y, int *u, int *v) { /* BT.601, 16-235 */
    int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
    *y = (66 * r + 129 * g + 25 * b + 128) / 256 + 16;
    *u = (-38 * r - 74 * g + 112 * b + 32768 + 128) / 256;
    *v = (112 * r - 94 * g - 18 * b + 32768 + 128) / 256;
}

/* the After Dark ramp: plum, violet, hot pink, sunset, champagne. From theme/tokens.json */
static const struct { int at; uint32_t rgb; } RAMP[] = {{0, 0x140a1a}, {70, 0x7a1fa8}, {140, 0xff1f8f}, {205, 0xff9e5e}, {255, 0xffe9f3}};
static uint32_t ramp(int v) {
    int i = 0;
    while (i < 3 && v > RAMP[i + 1].at) i++;
    int a = RAMP[i].at, b = RAMP[i + 1].at, t = v - a, n = b - a;
    uint32_t p = RAMP[i].rgb, q = RAMP[i + 1].rgb, r = 0;
    for (int s = 0; s <= 16; s += 8) r |= (uint32_t)(((int)(p >> s & 255) * (n - t) + (int)(q >> s & 255) * t) / n) << s;
    return r;
}

/* screen pixel o of n comes from picture pixel ... of s, in 16.16. Outside: -1 */
static void axis(int32_t *m, int n, int s, double scale, double shift, int flip, int *from, int *to) {
    *from = n; *to = 0;
    for (int o = 0; o < n; o++) {
        double p = (o + .5 - n / 2.0 - shift) / scale;
        if (flip) p = -p;
        p += s / 2.0;
        if (p < -1e-6 || p > s + 1e-6) { m[o] = -1; continue; }
        double q = p - .5; /* pixel centers */
        m[o] = (int32_t)((q < 0 ? 0 : q > s - 1 ? s - 1 : q) * 65536 + .5);
        if (o < *from) *from = o;
        *to = o + 1;
    }
}
void lens_make(struct lens *l, const struct look *k, int w, int h, int sw, int sh) {
    memset(l, 0, sizeof *l);
    l->sw = w; l->sh = h; l->behind = k->behind_rgb;
    /* the screen is drawn a quarter turn clockwise: your left to right is its top to bottom, your top to bottom its right to left */
    double fx = (double)sw / w, fy = (double)sh / h, s = (k->fit == FIT_FILL ? (fx > fy ? fx : fy) : (fx < fy ? fx : fy)) * clamp(k->zoom, 25, 800) / 100.0;
    double over_x = w * s - sw, over_y = h * s - sh; /* how much hangs off, or how much room is left */
    if (over_x < 0) over_x = -over_x;
    if (over_y < 0) over_y = -over_y;
    int same = s > .999 && s < 1.001;
    double shift_x = -k->pos_y / 200.0 * over_x, shift_y = k->pos_x / 200.0 * over_y;
    if (same) { shift_x = (int)shift_x; shift_y = (int)shift_y; s = 1; }
    axis(l->xm, sw, w, s, shift_x, k->flip_y, &l->x0, &l->x1);
    axis(l->ym, sh, h, s, shift_y, k->flip_x, &l->y0, &l->y1);
    int a, b;
    axis(l->cxm, sw / 2, w / 2, s, shift_x / 2, k->flip_y, &a, &b);
    axis(l->cym, sh / 2, h / 2, s, shift_y / 2, k->flip_x, &a, &b);
    l->x0 &= ~1; l->x1 = (l->x1 + 1) & ~1; l->y0 &= ~1; l->y1 = (l->y1 + 1) & ~1; /* whole color pixels */
    int32_t last = 0; /* the rounding above can take in one pixel outside the picture: give it its neighbor */
    for (int i = 0; i < sw; i++) { if (l->xm[i] < 0) l->xm[i] = i < l->x0 + 2 && l->x0 + 1 < sw && l->xm[l->x0 + 1] >= 0 ? l->xm[l->x0 + 1] : last; last = l->xm[i]; }
    last = 0;
    for (int i = 0; i < sh; i++) { if (l->ym[i] < 0) l->ym[i] = i < l->y0 + 2 && l->y0 + 1 < sh && l->ym[l->y0 + 1] >= 0 ? l->ym[l->y0 + 1] : last; last = l->ym[i]; }
    for (int i = 0; i < sw / 2; i++) if (l->cxm[i] < 0) l->cxm[i] = l->xm[2 * i] / 2 < (w / 2 - 1) << 16 ? l->xm[2 * i] / 2 : (w / 2 - 1) << 16;
    for (int i = 0; i < sh / 2; i++) if (l->cym[i] < 0) l->cym[i] = l->ym[2 * i] / 2 < (h / 2 - 1) << 16 ? l->ym[2 * i] / 2 : (h / 2 - 1) << 16;
    l->straight = s == 1 && !k->flip_y && !k->flip_x && (l->xm[l->x0] & 131071) == 0 && (l->ym[l->y0] & 131071) == 0;

    l->plain = !k->invert && k->color == 100 && !k->dark;
    l->chroma = (int16_t)((k->invert ? -1 : 1) * clamp(k->color, 0, 200) * 256 / 100 * (100 - clamp(k->dark, 0, 100)) / 100);
    for (int i = 0; i < 256; i++) {
        int y = clamp(i, 16, 235), d = clamp(k->dark, 0, 100), ry, ru, rv;
        if (k->invert) y = 251 - y;
        rgb_to_yuv(ramp((y - 16) * 255 / 219), &ry, &ru, &rv);
        l->ly[i] = (uint8_t)((y * (100 - d) + ry * d) / 100);
        l->lu[i] = (int16_t)(128 + (ru - 128) * d / 100);
        l->lv[i] = (int16_t)(128 + (rv - 128) * d / 100);
    }
    l->keyed = k->key;
    rgb_to_yuv(k->key_rgb, &l->ky, &l->ku, &l->kv);
    l->neutral = abs(l->ku - 128) + abs(l->kv - 128) < 24; /* black, white and gray have no hue, so go by brightness as well */
    l->lo = 2 + clamp(k->key_amount, 0, 100) * 3 / 2;
    int soft = 1 + clamp(k->key_soft, 0, 100);
    l->slope = 255 * 16 / soft;
}
int lens_solid(const struct lens *l, int w, int h) { return !l->keyed && l->x0 <= 0 && l->y0 <= 0 && l->x1 >= w && l->y1 >= h; }

/* one row of one plane, x0..x1, smoothly scaled */
static const uint8_t *fetch(uint8_t *restrict o, const uint8_t *p, int stride, int w, int h, const int32_t *xm, int32_t y, int x0, int x1, int straight) {
    int yi = y >> 16, yf = y >> 8 & 255;
    const uint8_t *a = p + (ptrdiff_t)yi * stride;
    if (straight) return a + (xm[x0] >> 16) - x0;
    const uint8_t *b = yi + 1 < h ? a + stride : a;
    uint8_t row[MAXW + 1];
    if (yf < 8) memcpy(row, a, w);
    else for (int x = 0; x < w; x++) row[x] = (uint8_t)((a[x] * (256 - yf) + b[x] * yf) >> 8);
    row[w] = row[w - 1];
    for (int x = x0; x < x1; x++) { int xi = xm[x] >> 16, xf = xm[x] >> 8 & 255; o[x] = (uint8_t)((row[xi] * (256 - xf) + row[xi + 1] * xf) >> 8); }
    return o;
}
static void blend(uint8_t *restrict o, const uint8_t *restrict s, const uint8_t *restrict a, int from, int to) {
    for (int x = from; x < to; x++) { unsigned v = s[x] * a[x] + o[x] * (255 - a[x]) + 128; o[x] = (uint8_t)((v + (v >> 8)) >> 8); }
}

struct rows { uint8_t y[2][MAXW], u[MAXW / 2], v[MAXW / 2], a[MAXW / 2]; }; /* two rows of brightness, one of color, one of cover */

static void lay(struct rows *r, const struct layer *in, int row, int w, int first) { /* row: even */
    const struct lens *l = in->lens;
    const struct pic *p = &in->pic;
    if (row < l->y0 || row >= l->y1) return;
    int x0 = l->x0, x1 = l->x1 < w ? l->x1 : w, c0 = x0 / 2, c1 = x1 / 2;
    if (x0 >= x1) return;
    uint8_t by[2][MAXW], bu[MAXW / 2], bv[MAXW / 2], ny[2][MAXW], nu[MAXW / 2], nv[MAXW / 2], a[MAXW / 2], wide[MAXW];
    const uint8_t *y[2], *u, *v;
    for (int i = 0; i < 2; i++) y[i] = fetch(by[i], p->y, p->sy, l->sw, l->sh, l->xm, l->ym[row + i], x0, x1, l->straight);
    u = fetch(bu, p->u, p->suv, l->sw / 2, l->sh / 2, l->cxm, l->cym[row / 2], c0, c1, l->straight);
    v = fetch(bv, p->v, p->suv, l->sw / 2, l->sh / 2, l->cxm, l->cym[row / 2], c0, c1, l->straight);
    if (l->keyed) {
        const uint8_t *y0 = y[0];
        int ky = l->ky, ku = l->ku, kv = l->kv, lo = l->lo, slope = l->slope, n = l->neutral;
        for (int x = c0; x < c1; x++) {
            int d = abs(u[x] - ku) + abs(v[x] - kv);
            if (n) d += abs(y0[2 * x] - ky);
            d = (d - lo) * slope >> 4;
            a[x] = (uint8_t)(d < 0 ? 0 : d > 255 ? 255 : d);
        }
    }
    if (!l->plain) {
        for (int x = c0; x < c1; x++) {
            int b = y[0][2 * x];
            int cu = ((u[x] - 128) * l->chroma >> 8) + l->lu[b], cv = ((v[x] - 128) * l->chroma >> 8) + l->lv[b];
            nu[x] = (uint8_t)clamp(cu, 16, 240); nv[x] = (uint8_t)clamp(cv, 16, 240);
        }
        for (int i = 0; i < 2; i++) for (int x = x0; x < x1; x++) ny[i][x] = l->ly[y[i][x]];
        y[0] = ny[0]; y[1] = ny[1]; u = nu; v = nv;
    }
    if (!l->keyed) {
        for (int i = 0; i < 2; i++) memcpy(r->y[i] + x0, y[i] + x0, x1 - x0);
        memcpy(r->u + c0, u + c0, c1 - c0); memcpy(r->v + c0, v + c0, c1 - c0); memset(r->a + c0, 255, c1 - c0);
        return;
    }
    (void)first;
    for (int x = c0; x < c1; x++) wide[2 * x] = wide[2 * x + 1] = a[x];
    for (int i = 0; i < 2; i++) blend(r->y[i], y[i], wide, x0, x1);
    blend(r->u, u, a, c0, c1); blend(r->v, v, a, c0, c1);
    for (int x = c0; x < c1; x++) { unsigned t = (255 - a[x]) * (255 - r->a[x]) + 128; r->a[x] = (uint8_t)(255 - ((t + (t >> 8)) >> 8)); }
}

static void argb(uint32_t *restrict o, const uint8_t *restrict y, const uint8_t *restrict u, const uint8_t *restrict v, const uint8_t *restrict a, int w) {
    int16_t ru[MAXW], gu[MAXW], bu[MAXW]; uint8_t aw[MAXW];
    for (int x = 0; x < w / 2; x++) {
        int d = u[x] - 128, e = v[x] - 128, r = (409 * e + 128) >> 8, g = (-100 * d - 208 * e + 128) >> 8, b = (516 * d + 128) >> 8;
        ru[2 * x] = ru[2 * x + 1] = (int16_t)r; gu[2 * x] = gu[2 * x + 1] = (int16_t)g; bu[2 * x] = bu[2 * x + 1] = (int16_t)b;
        aw[2 * x] = aw[2 * x + 1] = a[x];
    }
    for (int x = 0; x < w; x++) { /* the rows are already blended against black, which is just what the screen chip wants */
        int l = (298 * (y[x] - 16) + 128) >> 8, r = l + ru[x], g = l + gu[x], b = l + bu[x], m = aw[x];
        r = r < 0 ? 0 : r > m ? m : r; g = g < 0 ? 0 : g > m ? m : g; b = b < 0 ? 0 : b > m ? m : b;
        o[x] = (uint32_t)m << 24 | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
    }
}

void mix(const struct out *o, const struct layer *in, int n, int64_t behind, int from, int to) {
    int y = 16, u = 128, v = 128, solid = behind >= 0;
    if (solid) rgb_to_yuv((uint32_t)behind, &y, &u, &v);
    int skip = 0; /* anything under a picture that covers the whole screen can't be seen */
    for (int i = 1; i < n; i++) if (lens_solid(in[i].lens, o->w, o->h)) skip = i;
    struct rows r;
    for (int row = from; row < to; row += 2) {
        memset(r.y, y, sizeof r.y[0]); memset(r.y[1], y, o->w); memset(r.u, u, o->w / 2); memset(r.v, v, o->w / 2);
        memset(r.a, solid ? 255 : 0, o->w / 2);
        for (int i = skip; i < n; i++) lay(&r, &in[i], row, o->w, i == skip);
        if (o->kind == OUT_NV12) {
            for (int i = 0; i < 2; i++) memcpy(o->y + (ptrdiff_t)(row + i) * o->pitch, r.y[i], o->w);
            uint8_t line[MAXW];
            for (int x = 0; x < o->w / 2; x++) { line[2 * x] = r.u[x]; line[2 * x + 1] = r.v[x]; }
            memcpy(o->uv + (ptrdiff_t)(row / 2) * o->pitch, line, o->w);
        } else for (int i = 0; i < 2; i++) {
            uint32_t line[MAXW];
            argb(line, r.y[i], r.u, r.v, r.a, o->w);
            memcpy(o->y + (ptrdiff_t)(row + i) * o->pitch, line, (size_t)o->w * 4);
        }
    }
}

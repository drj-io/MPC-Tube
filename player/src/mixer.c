/* Works row by row in short buffers that fit the processor's fastest cache. Order: find the pixels (fit, zoom, flip),
 * work out the key from the original colors, recolor, then lay it over what's below.
 *
 * After Dark maps brightness to a color ramp, so it's a table lookup and needs no graphics chip. */
#include "mixer.h"
#include <math.h>
#include <arm_neon.h> /* every MPC we run on, and the Macs the tests run on */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define MAXW LENS_MAX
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
static void across_make(struct across *t, const int32_t *m, int n, int s) { /* n pixels on screen, s in the picture */
    t->ok = s >= 16;
    for (int o = 0; o < n && t->ok; o += 8) {
        int lo = s, hi = 0;
        for (int i = 0; i < 8; i++) { int x = m[o + i < n ? o + i : n - 1] >> 16, y = x + 1 < s ? x + 1 : s - 1; if (x < lo) lo = x; if (y > hi) hi = y; }
        if (lo > s - 16) lo = s - 16; /* never load past the end of the row */
        if (hi - lo > 15) { t->ok = 0; break; } /* made much smaller: one at a time, then */
        t->at[o / 8] = lo;
        for (int i = 0; i < 8; i++) {
            int32_t p = m[o + i < n ? o + i : n - 1];
            int x = p >> 16;
            t->a[o + i] = (uint8_t)(x - lo); t->b[o + i] = (uint8_t)((x + 1 < s ? x + 1 : s - 1) - lo); t->part[o + i] = (uint8_t)(p >> 8);
        }
    }
}
/* Not resized: start on an even pixel of the picture, so brightness and color can both be copied as they are */
static double whole_step(double shift, int s, int n) { int i = (int)shift; return ((s - n) / 2 - i) & 1 ? i + (i > 0 ? -1 : 1) : i; }
void lens_make(struct lens *l, const struct look *k, int hue, int w, int h, int sw, int sh) {
    memset(l, 0, sizeof *l);
    l->sw = w; l->sh = h; l->behind = k->behind_rgb;
    /* the screen is drawn a quarter turn clockwise: your left to right is its top to bottom, your top to bottom its right to left */
    double fx = (double)sw / w, fy = (double)sh / h, s = (k->fit == FIT_FILL ? (fx > fy ? fx : fy) : (fx < fy ? fx : fy)) * clamp(k->zoom, 25, 800) / 100.0;
    double over_x = w * s - sw, over_y = h * s - sh; /* how much hangs off, or how much room is left */
    if (over_x < 0) over_x = -over_x;
    if (over_y < 0) over_y = -over_y;
    int same = s > .999 && s < 1.001;
    double shift_x = -k->pos_y / 200.0 * over_x, shift_y = k->pos_x / 200.0 * over_y;
    if (same) { shift_x = whole_step(shift_x, w, sw); shift_y = whole_step(shift_y, h, sh); s = 1; }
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
    across_make(&l->ax, l->xm, sw, w); across_make(&l->acx, l->cxm, sw / 2, w / 2);
    l->straight = s == 1 && !k->flip_y && !k->flip_x && (l->xm[l->x0] & 131071) == 0 && (l->ym[l->y0] & 131071) == 0;

    l->dark = k->dark > 0; l->invert = k->invert != 0;
    l->turned = hue % 360 != 0;
    const double angle = hue * 3.14159265358979 / 180, c = cos(angle), sn = sin(angle);
    l->plain = !k->invert && k->color == 100 && !k->dark && !l->turned;
    l->chroma = (int16_t)((k->invert ? -1 : 1) * clamp(k->color, 0, 200) * 256 / 100 * (100 - clamp(k->dark, 0, 100)) / 100);
    l->cosine = (int16_t)lround(l->chroma * 32 * c); l->sine = (int16_t)lround(l->chroma * 32 * sn);
    for (int i = 0; i < 256; i++) {
        int y = clamp(i, 16, 235), d = clamp(k->dark, 0, 100), ry, ru, rv;
        if (k->invert) y = 251 - y;
        rgb_to_yuv(ramp((y - 16) * 255 / 219), &ry, &ru, &rv);
        l->ly[i] = (uint8_t)((y * (100 - d) + ry * d) / 100);
        if (l->turned) { /* After Dark's colors turn along */
            double tu = (ru - 128) * c - (rv - 128) * sn, tv = (ru - 128) * sn + (rv - 128) * c;
            ru = 128 + (int)lround(tu); rv = 128 + (int)lround(tv);
        }
        l->lu[i] = (uint8_t)clamp(128 + (ru - 128) * d / 100, 16, 240);
        l->lv[i] = (uint8_t)clamp(128 + (rv - 128) * d / 100, 16, 240);
    }
    l->keyed = k->key;
    l->low = 16 + clamp(k->key_low, 0, 100) * 219 / 100; l->high = 16 + clamp(k->key_high, 0, 100) * 219 / 100;
    if (k->key == KEY_LUMA && l->low <= 16 && l->high >= 235) l->keyed = KEY_OFF; /* all of it stays */
    rgb_to_yuv(k->key_rgb, &l->ky, &l->ku, &l->kv);
    l->neutral = abs(l->ku - 128) + abs(l->kv - 128) < 24; /* black, white and gray have no hue, so go by brightness as well */
    l->lo = 2 + clamp(k->key_amount, 0, 100) * 3 / 2;
    int soft = 1 + clamp(k->key_soft, 0, 100);
    l->slope = 255 * 16 / soft;
}
int lens_solid(const struct lens *l, int w, int h) { return !l->keyed && l->x0 <= 0 && l->y0 <= 0 && l->x1 >= w && l->y1 >= h; }

/* a + (b - a) * part / 256 */
static uint8x8_t between(uint8x8_t a, uint8x8_t b, uint8x8_t part) { return vshrn_n_u16(vmlsl_u8(vmlal_u8(vshll_n_u8(a, 8), b, part), a, part), 8); }

/* The last two picture rows, already resized to the screen's width. Enlarged, the next screen row mostly needs the same two */
struct lately { int row[2]; uint8_t px[2][MAXW + 8]; };
static const uint8_t *resized(struct lately *c, const uint8_t *p, int stride, int w, int row, const struct across *t, const int32_t *m, int x0, int x1) {
    uint8_t *o = c->px[row & 1];
    if (c->row[row & 1] == row) return o;
    c->row[row & 1] = row;
    p += (ptrdiff_t)row * stride;
    if (t->ok) for (int x = x0 & ~7; x < x1; x += 8) {
        uint8x16_t s = vld1q_u8(p + t->at[x / 8]);
        vst1_u8(o + x, between(vqtbl1_u8(s, vld1_u8(t->a + x)), vqtbl1_u8(s, vld1_u8(t->b + x)), vld1_u8(t->part + x)));
    } else for (int x = x0; x < x1; x++) { int i = m[x] >> 16, f = m[x] >> 8 & 255; o[x] = (uint8_t)((p[i] * (256 - f) + p[i + 1 < w ? i + 1 : i] * f) >> 8); }
    return o;
}
/* one row of one plane, x0..x1, smoothly resized */
static const uint8_t *fetch(uint8_t *restrict o, struct lately *c, const uint8_t *p, int stride, int w, int h, const struct across *t, const int32_t *xm, int32_t y, int x0, int x1, int straight) {
    int yi = y >> 16, yf = y >> 8 & 255;
    if (straight) return p + (ptrdiff_t)yi * stride + (xm[x0] >> 16) - x0;
    const uint8_t *a = resized(c, p, stride, w, yi, t, xm, x0, x1);
    if (yf < 8 || yi + 1 >= h) { memcpy(o + x0, a + x0, x1 - x0); return o; } /* a copy, because the next row may take its place */
    const uint8_t *b = resized(c, p, stride, w, yi + 1, t, xm, x0, x1);
    uint8x8_t part = vdup_n_u8((uint8_t)yf);
    for (int x = x0 & ~7; x < x1; x += 8) vst1_u8(o + x, between(vld1_u8(a + x), vld1_u8(b + x), part));
    return o;
}
/* o[x] = table[i[x]], 16 at a time. Buffers have room up to the next 16 */
struct table { uint8x16x4_t q[4]; };
static struct table table(const uint8_t *t) { struct table r; for (int i = 0; i < 4; i++) r.q[i] = vld1q_u8_x4(t + 64 * i); return r; }
static uint8x16_t look_up(const struct table *t, uint8x16_t i) {
    const uint8x16_t k = vdupq_n_u8(64);
    uint8x16_t r = vqtbl4q_u8(t->q[0], i);
    for (int j = 1; j < 4; j++) r = vqtbx4q_u8(r, t->q[j], i = vsubq_u8(i, k));
    return r;
}
static uint8x8_t tint(uint8x8_t c, int16x8_t chroma, uint8x8_t base) { /* ((c - 128) * chroma >> 8) + base, kept within 16 to 240 */
    int16x8_t d = vshlq_n_s16(vreinterpretq_s16_u16(vsubl_u8(c, vdup_n_u8(128))), 7);
    d = vaddq_s16(vqdmulhq_s16(d, chroma), vreinterpretq_s16_u16(vmovl_u8(base)));
    return vqmovun_s16(vminq_s16(vmaxq_s16(d, vdupq_n_s16(16)), vdupq_n_s16(240)));
}
/* the same with the hue turned: x * a + y * b, in 8192ths */
static uint8x8_t turn(int16x8_t x, int16x8_t a, int16x8_t y, int16x8_t b, uint8x8_t base) {
    int32x4_t lo = vmlal_s16(vmull_s16(vget_low_s16(x), vget_low_s16(a)), vget_low_s16(y), vget_low_s16(b)), hi = vmlal_high_s16(vmull_high_s16(x, a), y, b);
    int16x8_t d = vaddq_s16(vrshrn_high_n_s32(vrshrn_n_s32(lo, 13), hi, 13), vreinterpretq_s16_u16(vmovl_u8(base)));
    return vqmovun_s16(vminq_s16(vmaxq_s16(d, vdupq_n_s16(16)), vdupq_n_s16(240)));
}
static void blend(uint8_t *restrict o, const uint8_t *restrict s, const uint8_t *restrict a, int from, int to) {
    int x = from;
    for (; x + 16 <= to; x += 16) {
        uint8x16_t p = vld1q_u8(s + x), q = vld1q_u8(o + x), k = vld1q_u8(a + x), n = vmvnq_u8(k);
        uint16x8_t lo = vmlal_u8(vmull_u8(vget_low_u8(p), vget_low_u8(k)), vget_low_u8(q), vget_low_u8(n)), hi = vmlal_high_u8(vmull_high_u8(p, k), q, n);
        vst1q_u8(o + x, vraddhn_high_u16(vraddhn_u16(lo, vrshrq_n_u16(lo, 8)), hi, vrshrq_n_u16(hi, 8)));
    }
    for (; x < to; x++) { unsigned v = s[x] * a[x] + o[x] * (255 - a[x]) + 128; o[x] = (uint8_t)((v + (v >> 8)) >> 8); }
}

struct cache { struct lately y, u, v; };
struct rows { uint8_t y[2][MAXW + 16], u[MAXW / 2 + 8], v[MAXW / 2 + 8], a[MAXW / 2 + 8]; }; /* two rows of brightness, one of color, one of cover */

static void lay(struct rows *r, struct cache *c, const struct layer *in, int row, int w) { /* row: even */
    const struct lens *l = in->lens;
    const struct pic *p = &in->pic;
    if (row < l->y0 || row >= l->y1) return;
    int x0 = l->x0, x1 = l->x1 < w ? l->x1 : w, c0 = x0 / 2, c1 = x1 / 2;
    if (x0 >= x1) return;
    uint8_t by[2][MAXW + 16], bu[MAXW / 2 + 16], bv[MAXW / 2 + 16], ny[2][MAXW + 16], nu[MAXW / 2 + 16], nv[MAXW / 2 + 16], a[MAXW / 2], wide[MAXW];
    const uint8_t *y[2], *u, *v;
    for (int i = 0; i < 2; i++) y[i] = fetch(by[i], &c->y, p->y, p->sy, l->sw, l->sh, &l->ax, l->xm, l->ym[row + i], x0, x1, l->straight);
    u = fetch(bu, &c->u, p->u, p->suv, l->sw / 2, l->sh / 2, &l->acx, l->cxm, l->cym[row / 2], c0, c1, l->straight);
    v = fetch(bv, &c->v, p->v, p->suv, l->sw / 2, l->sh / 2, &l->acx, l->cxm, l->cym[row / 2], c0, c1, l->straight);
    if (l->keyed == KEY_LUMA) { /* how far each pixel is outside the range, or with the ends crossed, how far inside the gap. Fades out over the soft edge */
        const int low = l->low, high = l->high, gap = low > high, slope = l->slope;
        const uint8x8_t vlow = vdup_n_u8((uint8_t)low), vhigh = vdup_n_u8((uint8_t)high);
        int x = c0;
        for (; x + 8 <= c1; x += 8) { /* one of these for four pixels of brightness: their average */
            uint16x8_t sum = vpadalq_u8(vpaddlq_u8(vld1q_u8(y[0] + 2 * x)), vld1q_u8(y[1] + 2 * x));
            uint8x8_t p = vmin_u8(vmax_u8(vrshrn_n_u16(sum, 2), vdup_n_u8(16)), vdup_n_u8(235)), under = vqsub_u8(vlow, p), over = vqsub_u8(p, vhigh);
            uint16x8_t d = vmovl_u8(gap ? vmin_u8(under, over) : vmax_u8(under, over));
            vst1_u8(a + x, vmvn_u8(vqmovn_u16(vqshrn_high_n_u32(vqshrn_n_u32(vmull_n_u16(vget_low_u16(d), (uint16_t)slope), 4), vmull_high_n_u16(d, (uint16_t)slope), 4))));
        }
        for (; x < c1; x++) {
            int p = clamp((y[0][2 * x] + y[0][2 * x + 1] + y[1][2 * x] + y[1][2 * x + 1] + 2) >> 2, 16, 235), under = clamp(low - p, 0, 255), over = clamp(p - high, 0, 255);
            int d = gap ? (under < over ? under : over) : (under > over ? under : over);
            a[x] = (uint8_t)(255 - clamp(d * slope >> 4, 0, 255));
        }
    } else if (l->keyed) {
        const uint8_t *y0 = y[0];
        int ky = l->ky, ku = l->ku, kv = l->kv, lo = l->lo, slope = l->slope, n = l->neutral;
        int x = c0;
        for (; x + 8 <= c1; x += 8) {
            uint16x8_t d = vabal_u8(vabdl_u8(vld1_u8(u + x), vdup_n_u8((uint8_t)ku)), vld1_u8(v + x), vdup_n_u8((uint8_t)kv));
            if (n) d = vabal_u8(d, vld2_u8(y0 + 2 * x).val[0], vdup_n_u8((uint8_t)ky));
            d = vqsubq_u16(d, vdupq_n_u16((uint16_t)lo));
            vst1_u8(a + x, vqmovn_u16(vqshrn_high_n_u32(vqshrn_n_u32(vmull_n_u16(vget_low_u16(d), (uint16_t)slope), 4), vmull_high_n_u16(d, (uint16_t)slope), 4)));
        }
        for (; x < c1; x++) {
            int d = abs(u[x] - ku) + abs(v[x] - kv);
            if (n) d += abs(y0[2 * x] - ky);
            d = (d - lo) * slope >> 4;
            a[x] = (uint8_t)(d < 0 ? 0 : d > 255 ? 255 : d);
        }
    }
    if (!l->plain) {
        const struct table ly = table(l->ly), lu = table(l->lu), lv = table(l->lv);
        const int16x8_t chroma = vdupq_n_s16(l->chroma);
        int x = c0;
        if (l->turned) {
            const int16x8_t co = vdupq_n_s16(l->cosine), si = vdupq_n_s16(l->sine), minus = vdupq_n_s16((int16_t)-l->sine);
            for (; x + 8 <= c1; x += 8) {
                uint8x16_t b = vcombine_u8(vld2_u8(y[0] + 2 * x).val[0], vdup_n_u8(0));
                int16x8_t p = vreinterpretq_s16_u16(vsubl_u8(vld1_u8(u + x), vdup_n_u8(128))), q = vreinterpretq_s16_u16(vsubl_u8(vld1_u8(v + x), vdup_n_u8(128)));
                vst1_u8(nu + x, turn(p, co, q, minus, l->dark ? vget_low_u8(look_up(&lu, b)) : vdup_n_u8(128)));
                vst1_u8(nv + x, turn(p, si, q, co, l->dark ? vget_low_u8(look_up(&lv, b)) : vdup_n_u8(128)));
            }
            for (; x < c1; x++) {
                int b = y[0][2 * x], p = u[x] - 128, q = v[x] - 128;
                nu[x] = (uint8_t)clamp(((p * l->cosine - q * l->sine + 4096) >> 13) + l->lu[b], 16, 240); nv[x] = (uint8_t)clamp(((p * l->sine + q * l->cosine + 4096) >> 13) + l->lv[b], 16, 240);
            }
        } else for (; x + 8 <= c1; x += 8) {
            uint8x16_t b = vcombine_u8(vld2_u8(y[0] + 2 * x).val[0], vdup_n_u8(0));
            vst1_u8(nu + x, tint(vld1_u8(u + x), chroma, l->dark ? vget_low_u8(look_up(&lu, b)) : vdup_n_u8(128)));
            vst1_u8(nv + x, tint(vld1_u8(v + x), chroma, l->dark ? vget_low_u8(look_up(&lv, b)) : vdup_n_u8(128)));
        }
        for (; x < c1; x++) {
            int b = y[0][2 * x];
            nu[x] = (uint8_t)clamp(((u[x] - 128) * l->chroma >> 8) + l->lu[b], 16, 240); nv[x] = (uint8_t)clamp(((v[x] - 128) * l->chroma >> 8) + l->lv[b], 16, 240);
        }
        for (int i = 0; i < 2; i++) {
            for (x = x0; x + 16 <= x1; x += 16) {
                uint8x16_t b = vld1q_u8(y[i] + x);
                if (l->dark) b = look_up(&ly, b);
                else { b = vminq_u8(vmaxq_u8(b, vdupq_n_u8(16)), vdupq_n_u8(235)); if (l->invert) b = vsubq_u8(vdupq_n_u8(251), b); }
                vst1q_u8(ny[i] + x, b);
            }
            for (; x < x1; x++) ny[i][x] = l->ly[y[i][x]];
        }
        y[0] = ny[0]; y[1] = ny[1]; u = nu; v = nv;
    }
    if (!l->keyed) {
        for (int i = 0; i < 2; i++) memcpy(r->y[i] + x0, y[i] + x0, x1 - x0);
        memcpy(r->u + c0, u + c0, c1 - c0); memcpy(r->v + c0, v + c0, c1 - c0); memset(r->a + c0, 255, c1 - c0);
        return;
    }
    for (int x = c0; x < c1; x++) wide[2 * x] = wide[2 * x + 1] = a[x];
    for (int i = 0; i < 2; i++) blend(r->y[i], y[i], wide, x0, x1);
    blend(r->u, u, a, c0, c1); blend(r->v, v, a, c0, c1);
    for (int x = c0; x < c1; x++) { unsigned t = (255 - a[x]) * (255 - r->a[x]) + 128; r->a[x] = (uint8_t)(255 - ((t + (t >> 8)) >> 8)); }
}

/* The rows are already blended against black, which is just what the screen chip wants. The usual factors (298, 409, 100, 208,
 * 516, over 256) are split so that every step fits 16 bits. w: a multiple of 2, and the buffers have room up to the next 16 */
static void argb(uint32_t *restrict o, const uint8_t *restrict y, const uint8_t *restrict u, const uint8_t *restrict v, const uint8_t *restrict a, int w) {
    const uint8x8_t mid = vdup_n_u8(128);
    const int16x8_t none = vdupq_n_s16(0);
    for (int x = 0; x < w; x += 16) {
        int16x8_t d = vreinterpretq_s16_u16(vsubl_u8(vld1_u8(u + x / 2), mid)), e = vreinterpretq_s16_u16(vsubl_u8(vld1_u8(v + x / 2), mid));
        int16x8_t r = vaddq_s16(e, vrshrq_n_s16(vmulq_n_s16(e, 153), 8)), b = vaddq_s16(vshlq_n_s16(d, 1), vrshrq_n_s16(vshlq_n_s16(d, 2), 8));
        int16x8_t g = vsubq_s16(vrshrq_n_s16(vmlaq_n_s16(vmulq_n_s16(d, -100), e, 48), 8), e);
        uint8x8_t cover = vld1_u8(a + x / 2);
        int16x8x2_t rr = vzipq_s16(r, r), gg = vzipq_s16(g, g), bb = vzipq_s16(b, b);
        uint8x8x2_t aa = vzip_u8(cover, cover);
        for (int i = 0; i < 2; i++) {
            int16x8_t l = vreinterpretq_s16_u16(vsubl_u8(vld1_u8(y + x + 8 * i), vdup_n_u8(16))), m = vreinterpretq_s16_u16(vmovl_u8(aa.val[i]));
            l = vaddq_s16(l, vrshrq_n_s16(vmulq_n_s16(l, 42), 8));
#define PART(c) vqmovun_s16(vmaxq_s16(vminq_s16(vaddq_s16(l, c.val[i]), m), none))
            vst4_u8((uint8_t *)(o + x + 8 * i), ((uint8x8x4_t){{PART(bb), PART(gg), PART(rr), aa.val[i]}}));
#undef PART
        }
    }
}

void mix(const struct out *o, int outs, const struct layer *in, int n, int64_t behind, int from, int to) {
    int y = 16, u = 128, v = 128, solid = behind >= 0;
    if (solid) rgb_to_yuv((uint32_t)behind, &y, &u, &v);
    int skip = 0; /* anything under a picture that covers the whole screen can't be seen */
    for (int i = 1; i < n; i++) if (lens_solid(in[i].lens, o->w, o->h)) skip = i;
    struct rows r;
    struct cache was[2];
    for (int i = 0; i < 2; i++) for (int j = 0; j < 2; j++) was[i].y.row[j] = was[i].u.row[j] = was[i].v.row[j] = -1;
    int kinds = 0;
    for (int t = 0; t < outs; t++) kinds |= 1 << o[t].kind;
    for (int row = from; row < to; row += 2) {
        memset(r.y, y, sizeof r.y[0]); memset(r.y[1], y, o->w); memset(r.u, u, o->w / 2); memset(r.v, v, o->w / 2);
        memset(r.a, solid ? 255 : 0, o->w / 2);
        for (int i = skip; i < n; i++) lay(&r, &was[i], &in[i], row, o->w);
        if (kinds & 1 << OUT_NV12) {
            uint8_t line[MAXW];
            for (int x = 0; x < o->w / 2; x++) { line[2 * x] = r.u[x]; line[2 * x + 1] = r.v[x]; }
            for (int t = 0; t < outs; t++) if (o[t].kind == OUT_NV12) {
                for (int i = 0; i < 2; i++) memcpy(o[t].y + (ptrdiff_t)(row + i) * o[t].pitch, r.y[i], o->w);
                memcpy(o[t].uv + (ptrdiff_t)(row / 2) * o[t].pitch, line, o->w);
            }
        }
        if (kinds & 1 << OUT_ARGB) for (int i = 0; i < 2; i++) {
            uint32_t line[MAXW + 16];
            argb(line, r.y[i], r.u, r.v, r.a, o->w);
            for (int t = 0; t < outs; t++) if (o[t].kind == OUT_ARGB) memcpy(o[t].y + (ptrdiff_t)(row + i) * o[t].pitch, line, (size_t)o->w * 4);
        }
    }
}

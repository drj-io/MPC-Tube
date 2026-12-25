/* Is the hue turned right? Compares the mixer with the plain formula, on a picture of random colors. Also says how long it takes.
 *   colors        plugin/tests/test.sh runs it */
#include "../src/mixer.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
enum { W = 790, H = 1280 }; /* not a multiple of 16, so the leftovers at the end of a row are tested too */
static uint8_t Y[W * H], U[W * H / 4], V[W * H / 4], out[W * H * 2];
static struct lens l;
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static double draw(struct look k, int hue) {
    lens_make(&l, &k, hue, W, H, W, H);
    struct layer in = {{W, H, Y, U, V, W, W / 2}, &l};
    struct out o = {W, H, OUT_NV12, W, out, out + W * H};
    double t = ms();
    mix(&o, 1, &in, 1, 0, 0, H);
    return ms() - t;
}
static double keep(double v) { return v < 16 ? 16 : v > 240 ? 240 : v; }
int main(void) {
    int bad = 0;
    double worst = 0;
    for (int i = 0; i < W * H; i++) Y[i] = (uint8_t)(16 + rand() % 220);
    for (int i = 0; i < W * H / 4; i++) { U[i] = (uint8_t)(16 + rand() % 225); V[i] = (uint8_t)(16 + rand() % 225); }
    for (int hue = -180; hue <= 180; hue += 15) for (int color = 0; color <= 200; color += 50) for (int invert = 0; invert < 2; invert++) {
        struct look k = LOOK_PLAIN;
        k.color = (uint8_t)color; k.invert = (uint8_t)invert;
        draw(k, hue);
        double a = hue * M_PI / 180, s = color / 100.0 * (invert ? -1 : 1);
        for (int y = 0; y < H / 2; y++) for (int x = 0; x < W / 2; x++) {
            double u = U[y * (W / 2) + x] - 128, v = V[y * (W / 2) + x] - 128;
            double du = fabs(out[W * H + y * W + 2 * x] - keep(128 + s * (u * cos(a) - v * sin(a)))), dv = fabs(out[W * H + y * W + 2 * x + 1] - keep(128 + s * (u * sin(a) + v * cos(a))));
            if (du > worst) worst = du;
            if (dv > worst) worst = dv;
        }
        for (int i = 0; i < W * H && !invert; i++) bad |= out[i] != Y[i]; /* brightness stays */
    }
    if (worst > 1.01 || bad) { printf("FAIL  hue: off by %.2f, brightness %s\n", worst, bad ? "changed" : "kept"); return 1; }
    /* which way it turns: red, a third further, is green */
    int y, u, v;
    rgb_to_yuv(0xff0000, &y, &u, &v);
    for (int i = 0; i < W * H / 4; i++) { U[i] = (uint8_t)u; V[i] = (uint8_t)v; }
    draw(LOOK_PLAIN, 120);
    if (out[W * H] > 100 || out[W * H + 1] > 100) { printf("FAIL  red didn't turn green\n"); return 1; }
    /* After Dark's own colors turn along: half way round they're opposite */
    struct look k = LOOK_PLAIN;
    k.dark = 100;
    static uint8_t was[W * H * 2];
    draw(k, 0); for (int i = 0; i < W * H * 3 / 2; i++) was[i] = out[i];
    draw(k, 180);
    for (int i = W * H; i < W * H * 3 / 2; i++) if (abs(was[i] + out[i] - 256) > 1) { printf("FAIL  After Dark's colors didn't turn\n"); return 1; }
    double plain = 1e9, turned = 1e9; /* against another color setting: both redo every pixel */
    struct look c = LOOK_PLAIN;
    c.color = 90;
    for (int i = 0; i < 20; i++) { double t = draw(c, 0); if (t < plain) plain = t; t = draw(c, 40); if (t < turned) turned = t; }
    printf("ok    hue: within %.2f of the formula everywhere. One picture takes %.2f ms, and %.2f ms without it\n", worst, turned, plain);
    return 0;
}

/* Draws one picture the way the MPC would show it, as a PPM, for looking at and for comparing. Red-and-black squares mean see-through.
 *   still OUT.ppm nv12|argb BEHIND(rrggbb or mpc) FILE.tube FRAME LOOK [FILE.tube FRAME LOOK]     bottom first
 * LOOK: comma-separated, such as flipx,flipy,invert,whole,color=0,hue=90,dark=100,zoom=150,x=50,y=-50,key=00b140,amount=40,soft=20 or low=20,high=100 (a luma key) or just - */
#include "../src/mixer.h"
#include "../src/ready.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int hue;
static struct look parse(char *s) {
    hue = 0;
    struct look k = LOOK_PLAIN;
    for (char *t = strtok(s, ","); t; t = strtok(0, ",")) {
        char *e = strchr(t, '='); int v = e ? atoi(e + 1) : 0;
        if (e) *e = 0;
        if (!strcmp(t, "flipx")) k.flip_x = 1; else if (!strcmp(t, "flipy")) k.flip_y = 1; else if (!strcmp(t, "invert")) k.invert = 1;
        else if (!strcmp(t, "whole")) k.fit = FIT_WHOLE; else if (!strcmp(t, "hue")) hue = v; else if (!strcmp(t, "color")) k.color = v; else if (!strcmp(t, "dark")) k.dark = v;
        else if (!strcmp(t, "zoom")) k.zoom = v; else if (!strcmp(t, "x")) k.pos_x = v; else if (!strcmp(t, "y")) k.pos_y = v;
        else if (!strcmp(t, "amount")) k.key_amount = v; else if (!strcmp(t, "soft")) k.key_soft = v;
        else if (!strcmp(t, "key")) { k.key = 1; k.key_rgb = strtoul(e + 1, 0, 16); }
        else if (!strcmp(t, "low")) { k.key = KEY_LUMA; k.key_low = v; } else if (!strcmp(t, "high")) { k.key = KEY_LUMA; k.key_high = v; }
        else if (strcmp(t, "-")) { fprintf(stderr, "what's %s?\n", t); exit(2); }
    }
    return k;
}
int main(int argc, char **argv) {
    if (argc < 7) return 2;
    enum { W = 800, H = 1280 };
    static uint8_t mem[W * H * 4];
    static struct lens lens[2];
    int argb = !strcmp(argv[2], "argb"), n = 0;
    struct layer l[2]; struct ready r[2]; struct unpacker u[2];
    for (int a = 4; a + 2 < argc && n < 2; a += 3, n++) {
        if (ready_open(&r[n], argv[a]) || unpacker_open(&u[n]) || unpacker_get(&u[n], &r[n], atoi(argv[a + 1]))) { fprintf(stderr, "can't open %s\n", argv[a]); return 1; }
        struct look k = parse(argv[a + 2]);
        lens_make(&lens[n], &k, hue, r[n].head.w, r[n].head.h, W, H);
        AVFrame *f = u[n].pic;
        l[n] = (struct layer){{f->width, f->height, f->data[0], f->data[1], f->data[2], f->linesize[0], f->linesize[1]}, &lens[n]};
    }
    struct out o = {W, H, argb, argb ? W * 4 : W, mem, mem + W * H};
    int64_t behind = strcmp(argv[3], "mpc") ? (int64_t)strtoul(argv[3], 0, 16) : -1;
    for (int y = 0; y < H; y += 160) mix(&o, l, n, behind, y, y + 160);
    FILE *f = fopen(argv[1], "wb");
    if (!f) return 1;
    fprintf(f, "P6\n%d %d\n255\n", H, W);
    for (int Y = 0; Y < W; Y++) for (int X = 0; X < H; X++) { /* turned back upright */
        int x = W - 1 - Y, y = X, c[3];
        if (argb) {
            uint32_t p = ((uint32_t *)mem)[y * W + x]; int a = p >> 24, b[3] = {(X / 20 + Y / 20) % 2 ? 160 : 0, 0, 0};
            for (int i = 0; i < 3; i++) c[i] = (int)(p >> (16 - 8 * i) & 255) + b[i] * (255 - a) / 255;
        } else {
            double yy = 1.164 * (mem[y * W + x] - 16), uu = mem[W * H + y / 2 * W + x / 2 * 2] - 128, vv = mem[W * H + y / 2 * W + x / 2 * 2 + 1] - 128;
            c[0] = (int)(yy + 1.596 * vv + .5); c[1] = (int)(yy - .392 * uu - .813 * vv + .5); c[2] = (int)(yy + 2.017 * uu + .5);
        }
        for (int i = 0; i < 3; i++) fputc(c[i] < 0 ? 0 : c[i] > 255 ? 255 : c[i], f);
    }
    return fclose(f) != 0;
}

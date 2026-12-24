/* mpctube-look: saves what a person sees on the MPC's screen right now, video layer included, as an upright PNG.
 *
 *   mpctube-look            lists the lit layers
 *   mpctube-look OUT.png    also saves the picture
 *
 * A screenshot from the MPC app shows only the app's own drawing: our video sits on a layer above it, which only the
 * display itself can show. This reads every lit layer and stacks them the way the display does.
 * It only looks: it never becomes master of the display, and it sets nothing. Run it as root.
 * Each layer is read at a slightly different moment, so a moving video can be a frame ahead of the page under it. */
#include "display.h"
#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

struct layer {
    uint32_t id, fb, w, h, format, pitch[2], offset[2], handle;
    int x, y, zpos;                 /* where it sits on the screen, and how far up the stack */
    uint32_t cw, ch, sx, sy, sw, sh; /* its size on the screen, and the part of the picture it shows */
    unsigned alpha;                  /* 65535: solid */
    int hd, full;                    /* how its colors are stored: BT.709 instead of BT.601, 0 to 255 instead of 16 to 235 */
};

static uint64_t prop(int fd, uint32_t plane, const char *name, uint64_t or) {
    uint32_t ids[64];
    uint64_t vals[64];
    struct drm_mode_obj_get_properties g = {.props_ptr = (uintptr_t)ids, .prop_values_ptr = (uintptr_t)vals, .count_props = 64, .obj_id = plane, .obj_type = DRM_MODE_OBJECT_PLANE};
    if (ioctl(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &g)) return or;
    for (unsigned i = 0; i < g.count_props && i < 64; i++) {
        struct drm_mode_get_property p = {.prop_id = ids[i]};
        if (!ioctl(fd, DRM_IOCTL_MODE_GETPROPERTY, &p) && !strcmp(p.name, name)) return vals[i];
    }
    return or;
}

static int clamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* One layer onto the screen's picture (3 bytes a pixel), the nearest pixel each time. */
static void stack(uint8_t *screen, int W, int H, const struct layer *l, const uint8_t *p) {
    for (int y = 0; y < (int)l->ch; y++) {
        int Y = l->y + y, v = (int)(l->sy + (uint64_t)y * l->sh / l->ch);
        if (Y < 0 || Y >= H || v >= (int)l->h) continue;
        for (int x = 0; x < (int)l->cw; x++) {
            int X = l->x + x, u = (int)(l->sx + (uint64_t)x * l->sw / l->cw);
            if (X < 0 || X >= W || u >= (int)l->w) continue;
            uint8_t *o = screen + ((size_t)Y * W + X) * 3;
            int r, g, b, a = 255;
            if (l->format == DRM_FORMAT_NV12) {
                const uint8_t *c = p + l->offset[1] + (size_t)(v / 2) * l->pitch[1] + (u & ~1);
                /* times 256. The stage stores BT.601, 16 to 235, which is also what a layer shows unless it's told otherwise */
                static const int k[2][2][5] = {{{298, 409, 100, 208, 516}, {256, 359, 88, 183, 454}}, {{298, 459, 55, 136, 541}, {256, 403, 48, 120, 475}}};
                const int *m = k[l->hd][l->full];
                int luma = (p[l->offset[0] + (size_t)v * l->pitch[0] + u] - (l->full ? 0 : 16)) * m[0], cb = c[0] - 128, cr = c[1] - 128;
                r = clamp((luma + m[1] * cr + 128) >> 8), g = clamp((luma - m[2] * cb - m[3] * cr + 128) >> 8), b = clamp((luma + m[4] * cb + 128) >> 8);
            } else {
                const uint8_t *s = p + l->offset[0] + (size_t)v * l->pitch[0] + (size_t)u * 4;
                b = s[0], g = s[1], r = s[2];
                if (l->format == DRM_FORMAT_ARGB8888) a = s[3];
                /* colors in a see-through picture are already multiplied by its alpha */
                if (a < 255) { r = clamp(r + o[0] * (255 - a) / 255), g = clamp(g + o[1] * (255 - a) / 255), b = clamp(b + o[2] * (255 - a) / 255); }
            }
            if (l->alpha < 65535) { r = (int)((r * (uint64_t)l->alpha + o[0] * (uint64_t)(65535 - l->alpha)) / 65535), g = (int)((g * (uint64_t)l->alpha + o[1] * (uint64_t)(65535 - l->alpha)) / 65535), b = (int)((b * (uint64_t)l->alpha + o[2] * (uint64_t)(65535 - l->alpha)) / 65535); }
            o[0] = (uint8_t)r, o[1] = (uint8_t)g, o[2] = (uint8_t)b;
        }
    }
}

/* A PNG without compression: nothing to link, and the pictures are small enough. */
static uint32_t crc_table[256];
static uint32_t crc(uint32_t c, const uint8_t *p, size_t n) {
    if (!crc_table[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t k = i; for (int j = 0; j < 8; j++) k = k & 1 ? 0xedb88320u ^ (k >> 1) : k >> 1; crc_table[i] = k; }
    for (size_t i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 255] ^ (c >> 8);
    return c;
}
static void be32(uint8_t *o, uint32_t v) { o[0] = (uint8_t)(v >> 24), o[1] = (uint8_t)(v >> 16), o[2] = (uint8_t)(v >> 8), o[3] = (uint8_t)v; }
static int chunk(FILE *f, const char *type, const uint8_t *data, size_t n) {
    uint8_t head[8], tail[4];
    be32(head, (uint32_t)n), memcpy(head + 4, type, 4);
    be32(tail, ~crc(crc(~0u, head + 4, 4), data, n));
    return fwrite(head, 1, 8, f) == 8 && fwrite(data, 1, n, f) == n && fwrite(tail, 1, 4, f) == 4 ? 0 : -1;
}
static int png(const char *path, const uint8_t *rgb, int w, int h) {
    size_t line = (size_t)w * 3 + 1, raw = line * h, blocks = (raw + 65534) / 65535, n = 2 + raw + blocks * 5 + 4, at = 2, done = 0;
    uint8_t *z = malloc(n), *rows = malloc(raw), head[13];
    if (!z || !rows) return -1;
    uint32_t a = 1, b = 0;
    for (int y = 0; y < h; y++) { rows[y * line] = 0; memcpy(rows + y * line + 1, rgb + (size_t)y * w * 3, (size_t)w * 3); }
    for (size_t i = 0; i < raw; i++) { a = (a + rows[i]) % 65521; b = (b + a) % 65521; }
    z[0] = 0x78, z[1] = 0x01;
    while (done < raw) {
        size_t k = raw - done > 65535 ? 65535 : raw - done;
        z[at++] = done + k == raw, z[at++] = (uint8_t)k, z[at++] = (uint8_t)(k >> 8), z[at++] = (uint8_t)~k, z[at++] = (uint8_t)(~k >> 8);
        memcpy(z + at, rows + done, k), at += k, done += k;
    }
    be32(z + at, b << 16 | a), at += 4;
    be32(head, (uint32_t)w), be32(head + 4, (uint32_t)h), head[8] = 8, head[9] = 2, head[10] = head[11] = head[12] = 0;
    FILE *f = fopen(path, "wb");
    int bad = !f || fwrite("\x89PNG\r\n\x1a\n", 1, 8, f) != 8 || chunk(f, "IHDR", head, 13) || chunk(f, "IDAT", z, at) || chunk(f, "IEND", head, 0);
    if (f && fclose(f)) bad = 1;
    free(z), free(rows);
    return bad ? -1 : 0;
}

static int by_height(const void *a, const void *b) { return ((const struct layer *)a)->zpos - ((const struct layer *)b)->zpos; }

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : 0;
    for (int card = 0; card < 4; card++) {
        char path[64];
        snprintf(path, sizeof path, "/dev/dri/card%d", card);
        int fd = open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        ioctl(fd, DRM_IOCTL_DROP_MASTER, 0); /* never take the display: the MPC app owns it */
        struct drm_set_client_cap cap = {.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES, .value = 1};
        ioctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &cap);
        cap = (struct drm_set_client_cap){.capability = DRM_CLIENT_CAP_ATOMIC, .value = 1}; /* only to be told where each layer sits */
        ioctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &cap);
        uint32_t planes[32];
        struct drm_mode_get_plane_res pr = {.plane_id_ptr = (uintptr_t)planes, .count_planes = 32};
        struct layer lit[32];
        int n = 0;
        if (ioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr)) { close(fd); continue; }
        for (unsigned i = 0; i < pr.count_planes && i < 32; i++) {
            struct drm_mode_get_plane g = {.plane_id = planes[i]};
            if (ioctl(fd, DRM_IOCTL_MODE_GETPLANE, &g) || !g.fb_id) continue;
            struct drm_mode_fb_cmd2 f = {.fb_id = g.fb_id};
            if (ioctl(fd, DRM_IOCTL_MODE_GETFB2, &f)) { fprintf(stderr, "layer %u: %s\n", planes[i], strerror(errno)); continue; }
            struct layer *l = &lit[n++];
            *l = (struct layer){.id = planes[i], .fb = g.fb_id, .w = f.width, .h = f.height, .format = f.pixel_format, .pitch = {f.pitches[0], f.pitches[1]}, .offset = {f.offsets[0], f.offsets[1]}, .handle = f.handles[0],
                                .x = (int)prop(fd, planes[i], "CRTC_X", 0), .y = (int)prop(fd, planes[i], "CRTC_Y", 0), .zpos = (int)prop(fd, planes[i], "zpos", i),
                                .cw = (uint32_t)prop(fd, planes[i], "CRTC_W", f.width), .ch = (uint32_t)prop(fd, planes[i], "CRTC_H", f.height),
                                .sx = (uint32_t)(prop(fd, planes[i], "SRC_X", 0) >> 16), .sy = (uint32_t)(prop(fd, planes[i], "SRC_Y", 0) >> 16),
                                .sw = (uint32_t)(prop(fd, planes[i], "SRC_W", (uint64_t)f.width << 16) >> 16), .sh = (uint32_t)(prop(fd, planes[i], "SRC_H", (uint64_t)f.height << 16) >> 16),
                                .alpha = (unsigned)prop(fd, planes[i], "alpha", 65535),
                                .hd = prop(fd, planes[i], "COLOR_ENCODING", 0) == 1, .full = prop(fd, planes[i], "COLOR_RANGE", 0) == 1};
            for (int k = 1; k < 4; k++) if (f.handles[k] && f.handles[k] != f.handles[0]) { struct drm_gem_close c = {.handle = f.handles[k]}; ioctl(fd, DRM_IOCTL_GEM_CLOSE, &c); }
        }
        if (!n) { close(fd); continue; }
        qsort(lit, (size_t)n, sizeof *lit, by_height);
        int W = (int)lit[0].cw, H = (int)lit[0].ch, turn = display_turn(), bad = 0; /* the lowest layer is the MPC's own screen, and fills it */
        uint8_t *screen = calloc((size_t)W * H, 3);
        for (int i = 0; i < n; i++) {
            struct layer *l = &lit[i];
            printf("layer %u: %ux%u %.4s at %d,%d as %ux%u, height %d%s\n", l->id, l->w, l->h, (char *)&l->format, l->x, l->y, l->cw, l->ch, l->zpos, i ? "" : " (the MPC's own screen)");
            if (!out || !screen) continue;
            if (l->format != DRM_FORMAT_NV12 && l->format != DRM_FORMAT_ARGB8888 && l->format != DRM_FORMAT_XRGB8888) { fprintf(stderr, "layer %u: a kind of picture this can't read\n", l->id); bad = 1; continue; }
            struct drm_mode_map_dumb m = {.handle = l->handle};
            size_t size = l->format == DRM_FORMAT_NV12 ? l->offset[1] + (size_t)l->pitch[1] * ((l->h + 1) / 2) : l->offset[0] + (size_t)l->pitch[0] * l->h;
            void *p = !l->handle || ioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &m) ? MAP_FAILED : mmap(0, size, PROT_READ, MAP_SHARED, fd, (off_t)m.offset);
            if (p == MAP_FAILED) { fprintf(stderr, "layer %u: can't read it (%s). Root?\n", l->id, strerror(errno)); bad = 1; continue; }
            stack(screen, W, H, l, p);
            munmap(p, size);
        }
        for (int i = 0; i < n; i++) if (lit[i].handle) { struct drm_gem_close c = {.handle = lit[i].handle}; ioctl(fd, DRM_IOCTL_GEM_CLOSE, &c); }
        close(fd);
        if (out && screen) {
            /* The MPC draws its screen turned by `turn` quarters clockwise: turn it back */
            int w = turn & 1 ? H : W, h = turn & 1 ? W : H;
            uint8_t *up = malloc((size_t)w * h * 3);
            for (int y = 0; up && y < h; y++)
                for (int x = 0; x < w; x++) {
                    int sx = turn == 1 ? W - 1 - y : turn == 2 ? W - 1 - x : turn == 3 ? y : x, sy = turn == 1 ? x : turn == 2 ? H - 1 - y : turn == 3 ? H - 1 - x : y;
                    memcpy(up + ((size_t)y * w + x) * 3, screen + ((size_t)sy * W + sx) * 3, 3);
                }
            if (!up || png(out, up, w, h)) { fprintf(stderr, "can't write %s\n", out); bad = 1; }
            else printf("%s: %d x %d\n", out, w, h);
            free(up);
        }
        free(screen);
        return bad;
    }
    fprintf(stderr, "no display with a lit layer\n");
    return 1;
}

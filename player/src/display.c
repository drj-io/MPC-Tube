/* The MPC app stays in charge of the display. We open our own connection for buffers, and borrow the app's connection
 * (pidfd_getfd) only for SETPLANE. Never change settings on the borrowed one: it's shared with the app.
 * The buffers are ours, so if this process dies the kernel removes the picture. */
#define _GNU_SOURCE
#include "display.h"
#include <stdlib.h>
#include <time.h>

/* the pretend screen: 800 x 1280, refreshing on a fixed 56.5 Hz grid, and showing a picture blocks until the next one */
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
int display_open_dry(struct display *d) {
    *d = (struct display){.fd = -1, .mpc = -1, .w = 800, .h = 1280, .refresh_ms = 1e3 / 56.5, .dry = 1};
    return 0;
}
static int dry_surface(struct display *d, struct surface *s, int clear) {
    uint8_t *p = calloc((size_t)d->w * d->h * 4, 1);
    if (!p) return -1;
    if (clear) { *s = (struct surface){.pitch = d->w * 4, .y = p}; return 0; }
    *s = (struct surface){.pitch = d->w, .y = p, .uv = p + (size_t)d->w * d->h};
    return 0;
}
static double dry_refresh(struct display *d, double t) { return ((long long)(t / d->refresh_ms) + 1) * d->refresh_ms; }
static void dry_wait(struct display *d) {
    double w = dry_refresh(d, now()) - now();
    if (w > 0) nanosleep(&(struct timespec){.tv_nsec = (long)(w * 1e6)}, 0);
}

#include <dirent.h>
#include <stdio.h>
#include <string.h>
/* The device tree says how the panel is mounted: 90 or 270 degrees. */
int display_turn(void) {
    const char *top = "/proc/device-tree";
    int turn = 1;
    DIR *d = opendir(top);
    for (struct dirent *e; d && (e = readdir(d));) {
        char path[400];
        uint8_t b[4];
        if (strncmp(e->d_name, "dsi@", 4)) continue;
        snprintf(path, sizeof path, "%s/%s/panel@0/rotation", top, e->d_name);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        if (fread(b, 1, 4, f) == 4) turn = ((b[2] << 8 | b[3]) / 90) % 4;
        fclose(f);
    }
    if (d) closedir(d);
    return turn;
}

#ifndef __linux__ /* a Mac only has the pretend screen */
int display_open(struct display *d, int pid) { (void)pid; return display_open_dry(d); }
int display_surface(struct display *d, struct surface *s) { return dry_surface(d, s, 0); }
int display_surface_clear(struct display *d, struct surface *s) { return dry_surface(d, s, 1); }
int display_show_at(struct display *d, const struct surface *s, struct place to) { (void)s; (void)to; dry_wait(d); d->lit = 1; return 0; }
int display_hide(struct display *d) { if (d->lit) dry_wait(d); d->lit = 0; return 0; }
int display_mpc_redrew(struct display *d) { (void)d; return 0; }
double display_next_refresh(struct display *d, double t) { return dry_refresh(d, t); }
void display_close(struct display *d) { d->lit = 0; }
#else
#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define CARD "/dev/dri/card0"
#define MAXN 32

static int fail(const char *what) { fprintf(stderr, "%s: %s\n", what, strerror(errno)); return -1; }
static int xioctl(int fd, unsigned long rq, void *a) { int r; do r = ioctl(fd, rq, a); while (r && errno == EINTR); return r; }

static int borrow(int pid) {
    char path[64], link[128];
    int pfd = syscall(SYS_pidfd_open, pid, 0);
    if (pfd < 0) return -1;
    for (int n = 0; n < 1024; n++) {
        snprintf(path, sizeof path, "/proc/%d/fd/%d", pid, n);
        ssize_t l = readlink(path, link, sizeof link - 1);
        if (l <= 0) continue;
        link[l] = 0;
        if (strcmp(link, CARD)) continue;
        int fd = syscall(SYS_pidfd_getfd, pfd, n, 0);
        close(pfd);
        return fd;
    }
    close(pfd);
    errno = ENOENT;
    return -1;
}

int display_open(struct display *d, int pid) {
    memset(d, 0, sizeof *d);
    d->mpc = -1;
    d->fd = open(CARD, O_RDWR | O_CLOEXEC);
    if (d->fd < 0) return fail(CARD);
    ioctl(d->fd, DRM_IOCTL_DROP_MASTER, 0); /* never take the display; harmless failure while the MPC has it */
    struct drm_set_client_cap cap = {.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES, .value = 1};
    if (xioctl(d->fd, DRM_IOCTL_SET_CLIENT_CAP, &cap)) return fail("SET_CLIENT_CAP");

    uint32_t crtcs[MAXN], planes[MAXN];
    struct drm_mode_card_res res = {.crtc_id_ptr = (uintptr_t)crtcs, .count_crtcs = MAXN};
    if (xioctl(d->fd, DRM_IOCTL_MODE_GETRESOURCES, &res)) return fail("GETRESOURCES");
    unsigned ci;
    for (ci = 0; ci < res.count_crtcs && ci < MAXN; ci++) {
        struct drm_mode_crtc c = {.crtc_id = crtcs[ci]};
        if (xioctl(d->fd, DRM_IOCTL_MODE_GETCRTC, &c) || !c.mode_valid || !c.fb_id) continue;
        d->crtc = c.crtc_id; d->pipe = ci; d->w = c.mode.hdisplay; d->h = c.mode.vdisplay;
        d->refresh_ms = (double)c.mode.htotal * c.mode.vtotal / c.mode.clock;
        break;
    }
    if (!d->crtc) { fprintf(stderr, "no active screen\n"); return -1; }

    struct drm_mode_get_plane_res pr = {.plane_id_ptr = (uintptr_t)planes, .count_planes = MAXN};
    if (xioctl(d->fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr)) return fail("GETPLANERESOURCES");
    for (unsigned i = 0; i < pr.count_planes && i < MAXN; i++) {
        uint32_t fmts[128];
        struct drm_mode_get_plane g = {.plane_id = planes[i], .format_type_ptr = (uintptr_t)fmts, .count_format_types = 128};
        if (xioctl(d->fd, DRM_IOCTL_MODE_GETPLANE, &g)) continue;
        if (g.crtc_id == d->crtc && g.fb_id) { d->base = planes[i]; d->base_fb = g.fb_id; }
        int nv12 = 0, argb = 0;
        for (unsigned k = 0; k < g.count_format_types && k < 128; k++) { nv12 |= fmts[k] == DRM_FORMAT_NV12; argb |= fmts[k] == DRM_FORMAT_ARGB8888; }
        if (!g.crtc_id && !g.fb_id && (g.possible_crtcs & (1u << ci)) && nv12 && argb) d->plane = planes[i];
    }
    if (!d->base) { fprintf(stderr, "can't find the MPC's own layer\n"); return -1; }
    if (!d->plane) { fprintf(stderr, "no spare layer that takes video\n"); return -1; }
    if (pid && (d->mpc = borrow(pid)) < 0) return fail("borrow the MPC's display connection");
    return 0;
}

static int surface(struct display *d, struct surface *s, int clear) {
    if (d->dry) return dry_surface(d, s, clear);
    struct drm_mode_create_dumb c = {.width = (d->w + 63) & ~63u, .height = clear ? d->h : d->h * 3 / 2, .bpp = clear ? 32 : 8};
    if (xioctl(d->fd, DRM_IOCTL_MODE_CREATE_DUMB, &c)) return fail("CREATE_DUMB");
    struct drm_mode_map_dumb m = {.handle = c.handle};
    if (xioctl(d->fd, DRM_IOCTL_MODE_MAP_DUMB, &m)) return fail("MAP_DUMB");
    uint8_t *p = mmap(0, c.size, PROT_READ | PROT_WRITE, MAP_SHARED, d->fd, m.offset);
    if (p == MAP_FAILED) return fail("mmap");
    struct drm_mode_fb_cmd2 f = {.width = d->w, .height = d->h, .pixel_format = DRM_FORMAT_NV12, .handles = {c.handle, c.handle},
                                 .pitches = {c.pitch, c.pitch}, .offsets = {0, c.pitch * d->h}};
    if (clear) { f.pixel_format = DRM_FORMAT_ARGB8888; f.handles[1] = f.pitches[1] = f.offsets[1] = 0; }
    if (xioctl(d->fd, DRM_IOCTL_MODE_ADDFB2, &f)) return fail("ADDFB2");
    *s = (struct surface){.fb = f.fb_id, .pitch = c.pitch, .y = p, .uv = clear ? 0 : p + (size_t)c.pitch * d->h};
    return 0;
}
int display_surface(struct display *d, struct surface *s) { return surface(d, s, 0); }
int display_surface_clear(struct display *d, struct surface *s) { return surface(d, s, 1); }

int display_show_at(struct display *d, const struct surface *s, struct place to) {
    if (d->dry) { dry_wait(d); d->lit = 1; return 0; }
    struct drm_mode_set_plane p = {.plane_id = d->plane, .crtc_id = d->crtc, .fb_id = s->fb, .crtc_x = to.x, .crtc_y = to.y, .crtc_w = to.w, .crtc_h = to.h,
                                   .src_w = d->w << 16, .src_h = d->h << 16};
    if (xioctl(d->mpc, DRM_IOCTL_MODE_SETPLANE, &p)) return fail("SETPLANE");
    d->lit = 1;
    return 0;
}

double display_next_refresh(struct display *d, double t) {
    if (d->dry) return dry_refresh(d, t);
    union drm_wait_vblank v = {.request = {.type = _DRM_VBLANK_RELATIVE | (d->pipe << _DRM_VBLANK_HIGH_CRTC_SHIFT)}}; /* asks when the last one was; doesn't wait */
    if (xioctl(d->fd, DRM_IOCTL_WAIT_VBLANK, &v)) return t + d->refresh_ms; /* the worst case */
    double r = v.reply.tval_sec * 1e3 + v.reply.tval_usec / 1e3;
    while (r <= t) r += d->refresh_ms;
    return r;
}

int display_mpc_redrew(struct display *d) {
    if (d->dry) return 0;
    struct drm_mode_get_plane g = {.plane_id = d->base};
    if (xioctl(d->fd, DRM_IOCTL_MODE_GETPLANE, &g) || g.fb_id == d->base_fb) return 0;
    d->base_fb = g.fb_id;
    return 1;
}

int display_hide(struct display *d) {
    if (!d->lit) return 0;
    if (d->dry) { dry_wait(d); d->lit = 0; return 0; }
    struct drm_mode_set_plane off = {.plane_id = d->plane};
    if (xioctl(d->mpc, DRM_IOCTL_MODE_SETPLANE, &off)) return fail("SETPLANE off (exiting removes it)");
    d->lit = 0;
    return 0;
}

void display_close(struct display *d) {
    if (d->lit && !display_hide(d)) fprintf(stderr, "layer off\n");
    if (d->mpc >= 0) close(d->mpc);
    if (d->fd >= 0) close(d->fd);
    d->mpc = d->fd = -1;
}
#endif
int display_show(struct display *d, const struct surface *s) { return display_show_at(d, s, (struct place){0, 0, (int)d->w, (int)d->h}); }

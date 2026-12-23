/* The MPC app stays in charge of the display. We open our own connection for buffers, and borrow the app's connection
 * (pidfd_getfd) only for SETPLANE. Never change settings on the borrowed one: it's shared with the app.
 * The buffers are ours, so if this process dies the kernel removes the picture. */
#define _GNU_SOURCE
#include "display.h"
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
        d->crtc = c.crtc_id; d->w = c.mode.hdisplay; d->h = c.mode.vdisplay;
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
        int nv12 = 0;
        for (unsigned k = 0; k < g.count_format_types && k < 128; k++) nv12 |= fmts[k] == DRM_FORMAT_NV12;
        if (!g.crtc_id && !g.fb_id && (g.possible_crtcs & (1u << ci)) && nv12) d->plane = planes[i];
    }
    if (!d->base) { fprintf(stderr, "can't find the MPC's own layer\n"); return -1; }
    if (!d->plane) { fprintf(stderr, "no spare layer that takes video\n"); return -1; }
    if (pid && (d->mpc = borrow(pid)) < 0) return fail("borrow the MPC's display connection");
    return 0;
}

int display_surface(struct display *d, struct surface *s) {
    struct drm_mode_create_dumb c = {.width = (d->w + 63) & ~63u, .height = d->h * 3 / 2, .bpp = 8};
    if (xioctl(d->fd, DRM_IOCTL_MODE_CREATE_DUMB, &c)) return fail("CREATE_DUMB");
    struct drm_mode_map_dumb m = {.handle = c.handle};
    if (xioctl(d->fd, DRM_IOCTL_MODE_MAP_DUMB, &m)) return fail("MAP_DUMB");
    uint8_t *p = mmap(0, c.size, PROT_READ | PROT_WRITE, MAP_SHARED, d->fd, m.offset);
    if (p == MAP_FAILED) return fail("mmap");
    struct drm_mode_fb_cmd2 f = {.width = d->w, .height = d->h, .pixel_format = DRM_FORMAT_NV12, .handles = {c.handle, c.handle},
                                 .pitches = {c.pitch, c.pitch}, .offsets = {0, c.pitch * d->h}};
    if (xioctl(d->fd, DRM_IOCTL_MODE_ADDFB2, &f)) return fail("ADDFB2");
    *s = (struct surface){.fb = f.fb_id, .pitch = c.pitch, .y = p, .uv = p + (size_t)c.pitch * d->h};
    return 0;
}

int display_show(struct display *d, const struct surface *s) {
    struct drm_mode_set_plane p = {.plane_id = d->plane, .crtc_id = d->crtc, .fb_id = s->fb, .crtc_w = d->w, .crtc_h = d->h,
                                   .src_w = d->w << 16, .src_h = d->h << 16};
    if (xioctl(d->mpc, DRM_IOCTL_MODE_SETPLANE, &p)) return fail("SETPLANE");
    d->lit = 1;
    return 0;
}

int display_mpc_redrew(struct display *d) {
    struct drm_mode_get_plane g = {.plane_id = d->base};
    if (xioctl(d->fd, DRM_IOCTL_MODE_GETPLANE, &g) || g.fb_id == d->base_fb) return 0;
    d->base_fb = g.fb_id;
    return 1;
}

int display_hide(struct display *d) {
    if (!d->lit) return 0;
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

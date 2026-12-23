/* hello-glass: show one still picture on a spare display layer of a running MPC, then take it away.
 *
 *   hello grab                 raw pixels of the MPC's own screen to stdout (read-only)
 *   hello show PID SECONDS     XR24 pixels (screen-sized, scanout orientation) from stdin
 *
 * The picture's buffer belongs to this process. Only SETPLANE goes through the MPC app's display connection
 * (borrowed with pidfd_getfd), so if this process dies the kernel drops the picture with it. */
#define _GNU_SOURCE
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <drm/drm_fourcc.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define CARD "/dev/dri/card0"
#define MAXN 32
static volatile sig_atomic_t stop;
static void on_sig(int s) { (void)s; stop = 1; }
static int die(const char *what) { fprintf(stderr, "%s: %s\n", what, strerror(errno)); return 1; }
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

int main(int argc, char **argv) {
    int grab = argc == 2 && !strcmp(argv[1], "grab");
    if (!grab && !(argc == 4 && !strcmp(argv[1], "show"))) { fprintf(stderr, "usage: hello grab | hello show PID SECONDS\n"); return 2; }

    int fd = open(CARD, O_RDWR | O_CLOEXEC);
    if (fd < 0) return die(CARD);
    ioctl(fd, DRM_IOCTL_DROP_MASTER, 0); /* never hold the display; fails harmlessly while the MPC has it */

    uint32_t crtcs[MAXN], planes[MAXN];
    struct drm_mode_card_res res = {.crtc_id_ptr = (uintptr_t)crtcs, .count_crtcs = MAXN};
    if (xioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res)) return die("GETRESOURCES");
    struct drm_mode_crtc crtc = {0};
    unsigned ci;
    for (ci = 0; ci < res.count_crtcs && ci < MAXN; ci++) {
        crtc = (struct drm_mode_crtc){.crtc_id = crtcs[ci]};
        if (!xioctl(fd, DRM_IOCTL_MODE_GETCRTC, &crtc) && crtc.mode_valid && crtc.fb_id) break;
        crtc.crtc_id = 0;
    }
    if (!crtc.crtc_id) { fprintf(stderr, "no active screen\n"); return 1; }
    uint32_t w = crtc.mode.hdisplay, h = crtc.mode.vdisplay;
    fprintf(stderr, "screen %ux%u crtc %u\n", w, h, crtc.crtc_id);

    if (grab) {
        struct drm_mode_fb_cmd2 f = {.fb_id = crtc.fb_id};
        if (xioctl(fd, DRM_IOCTL_MODE_GETFB2, &f)) return die("GETFB2");
        struct drm_prime_handle p = {.handle = f.handles[0], .flags = DRM_CLOEXEC};
        if (xioctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &p)) return die("PRIME");
        uint8_t *px = mmap(0, (size_t)f.pitches[0] * f.height, PROT_READ, MAP_SHARED, p.fd, 0);
        if (px == MAP_FAILED) return die("mmap");
        for (uint32_t y = 0; y < f.height; y++) fwrite(px + (size_t)y * f.pitches[0], 4, f.width, stdout);
        return 0;
    }

    int pid = atoi(argv[2]), secs = atoi(argv[3]);
    if (pid <= 1 || secs < 1 || secs > 10) { fprintf(stderr, "bad pid, or seconds not 1-10\n"); return 2; }

    /* our own buffer, filled before anything touches the screen */
    struct drm_mode_create_dumb d = {.width = w, .height = h, .bpp = 32};
    if (xioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &d)) return die("CREATE_DUMB");
    struct drm_mode_map_dumb m = {.handle = d.handle};
    if (xioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &m)) return die("MAP_DUMB");
    uint8_t *px = mmap(0, d.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, m.offset);
    if (px == MAP_FAILED) return die("mmap");
    for (uint32_t y = 0; y < h; y++)
        if (fread(px + (size_t)y * d.pitch, 4, w, stdin) != w) { fprintf(stderr, "picture too short\n"); return 1; }
    struct drm_mode_fb_cmd2 fb = {.width = w, .height = h, .pixel_format = DRM_FORMAT_XRGB8888, .handles = {d.handle}, .pitches = {d.pitch}};
    if (xioctl(fd, DRM_IOCTL_MODE_ADDFB2, &fb)) return die("ADDFB2");

    /* a spare overlay that can reach this screen: not in use, does XR24 */
    struct drm_mode_get_plane_res pr = {.plane_id_ptr = (uintptr_t)planes, .count_planes = MAXN};
    if (xioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr)) return die("GETPLANERESOURCES");
    uint32_t plane = 0;
    for (unsigned i = 0; i < pr.count_planes && i < MAXN; i++) {
        uint32_t fmts[128];
        struct drm_mode_get_plane g = {.plane_id = planes[i], .format_type_ptr = (uintptr_t)fmts, .count_format_types = 128};
        if (xioctl(fd, DRM_IOCTL_MODE_GETPLANE, &g)) continue;
        int xr = 0;
        for (unsigned k = 0; k < g.count_format_types && k < 128; k++) xr |= fmts[k] == DRM_FORMAT_XRGB8888;
        fprintf(stderr, "plane %u crtc %u fb %u reach %d xr24 %d\n", planes[i], g.crtc_id, g.fb_id, !!(g.possible_crtcs & (1u << ci)), xr);
        if (!g.crtc_id && !g.fb_id && (g.possible_crtcs & (1u << ci)) && xr) plane = planes[i]; /* last one = topmost */
    }
    if (!plane) { fprintf(stderr, "no spare layer\n"); return 1; }

    int mpc = borrow(pid);
    if (mpc < 0) return die("borrow display connection");
    struct sigaction sa = {.sa_handler = on_sig};
    sigaction(SIGINT, &sa, 0); sigaction(SIGTERM, &sa, 0); sigaction(SIGHUP, &sa, 0); sigaction(SIGPIPE, &sa, 0);

    struct drm_mode_set_plane on = {.plane_id = plane, .crtc_id = crtc.crtc_id, .fb_id = fb.fb_id, .crtc_w = w, .crtc_h = h, .src_w = w << 16, .src_h = h << 16};
    struct drm_mode_set_plane off = {.plane_id = plane};
    int rc = 0;
    if (xioctl(mpc, DRM_IOCTL_MODE_SETPLANE, &on)) rc = die("SETPLANE on");
    else {
        fprintf(stderr, "ON  layer %u\n", plane);
        struct timespec t = {.tv_nsec = 50000000};
        for (int i = 0; i < secs * 20 && !stop; i++) nanosleep(&t, 0);
        if (xioctl(mpc, DRM_IOCTL_MODE_SETPLANE, &off)) rc = die("SETPLANE off (closing removes it)");
        else fprintf(stderr, "OFF layer %u\n", plane);
    }
    close(mpc);
    return rc; /* exit closes fd: framebuffer and buffer are freed */
}

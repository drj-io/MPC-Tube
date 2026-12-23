/* moving-glass: loop frames on a spare display layer of a running MPC, stepping up the frame rate.
 *
 *   loop dry  PID FRAMES FPS:SECONDS...    everything except switching the layer on
 *   loop show PID FRAMES FPS:SECONDS...
 *   loop watch REDRAWS SECONDS             read-only: exits 0 once the MPC has redrawn its screen that often, 3 if it hasn't
 *
 * Frames come from stdin: XR24, screen-sized, scanout orientation. They're copied into one of two buffers owned by this
 * process; only SETPLANE uses the MPC app's display connection. Stops on any display error, on a slow update,
 * if the MPC app goes away, or on SIGTERM. Exits 0 only if every stage ran to the end. */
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
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define CARD "/dev/dri/card0"
#define MAXN 32
#define SLOW_MS 250.0
static volatile sig_atomic_t stop;
static void on_sig(int s) { (void)s; stop = 1; }
static int die(const char *what) { fprintf(stderr, "%s: %s\n", what, strerror(errno)); return 1; }
static int xioctl(int fd, unsigned long rq, void *a) { int r; do r = ioctl(fd, rq, a); while (r && errno == EINTR); return r; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void sleep_until(double ms) {
    struct timespec t = {.tv_sec = (time_t)(ms / 1e3)};
    t.tv_nsec = (long)((ms - t.tv_sec * 1e3) * 1e6);
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, 0);
}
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

/* Counts how often the MPC swaps its own screen buffer. Changes nothing. */
static int watch(int want, int secs) {
    int fd = open(CARD, O_RDWR | O_CLOEXEC);
    if (fd < 0) return die(CARD);
    ioctl(fd, DRM_IOCTL_DROP_MASTER, 0);
    uint32_t crtcs[MAXN], last = 0;
    struct drm_mode_card_res res = {.crtc_id_ptr = (uintptr_t)crtcs, .count_crtcs = MAXN};
    if (xioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res)) return die("GETRESOURCES");
    struct drm_mode_crtc c = {0};
    for (unsigned i = 0; i < res.count_crtcs && i < MAXN; i++) {
        c = (struct drm_mode_crtc){.crtc_id = crtcs[i]};
        if (!xioctl(fd, DRM_IOCTL_MODE_GETCRTC, &c) && c.mode_valid && c.fb_id) break;
        c.crtc_id = 0;
    }
    if (!c.crtc_id) { fprintf(stderr, "no active screen\n"); return 1; }
    uint32_t id = c.crtc_id;
    last = c.fb_id;
    int seen = 0;
    for (double end = now() + secs * 1e3; now() < end && seen < want;) {
        sleep_until(now() + 10);
        c = (struct drm_mode_crtc){.crtc_id = id};
        if (!xioctl(fd, DRM_IOCTL_MODE_GETCRTC, &c) && c.fb_id != last) { seen++; last = c.fb_id; }
    }
    fprintf(stderr, "MPC redraws seen: %d\n", seen);
    return seen >= want ? 0 : 3;
}

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "watch")) return watch(atoi(argv[2]), atoi(argv[3]));
    if (argc < 5 || (strcmp(argv[1], "show") && strcmp(argv[1], "dry"))) { fprintf(stderr, "usage: loop dry|show PID FRAMES FPS:SECONDS...\n"); return 2; }
    int show = !strcmp(argv[1], "show"), pid = atoi(argv[2]), n = atoi(argv[3]);
    if (pid <= 1 || n < 1 || n > 240) { fprintf(stderr, "bad pid or frame count\n"); return 2; }
    int total = 0;
    for (int a = 4; a < argc; a++) {
        int fps, secs;
        if (sscanf(argv[a], "%d:%d", &fps, &secs) != 2 || fps < 1 || fps > 60 || secs < 1) { fprintf(stderr, "bad stage %s\n", argv[a]); return 2; }
        total += secs;
    }
    if (total > 90) { fprintf(stderr, "90 seconds at most\n"); return 2; }
    setpriority(PRIO_PROCESS, 0, 10); /* the music always wins */

    int fd = open(CARD, O_RDWR | O_CLOEXEC);
    if (fd < 0) return die(CARD);
    ioctl(fd, DRM_IOCTL_DROP_MASTER, 0);
    struct drm_set_client_cap cap = {.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES, .value = 1}; /* our connection only: lists the MPC's main layer too */
    if (xioctl(fd, DRM_IOCTL_SET_CLIENT_CAP, &cap)) return die("SET_CLIENT_CAP");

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
    size_t frame = (size_t)w * h * 4;

    uint8_t *film = malloc(frame * n);
    if (!film) return die("malloc");
    if (fread(film, frame, n, stdin) != (size_t)n) { fprintf(stderr, "film too short\n"); return 1; }

    uint32_t fb[2]; uint8_t *px[2]; uint32_t pitch = 0;
    for (int i = 0; i < 2; i++) {
        struct drm_mode_create_dumb d = {.width = w, .height = h, .bpp = 32};
        if (xioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &d)) return die("CREATE_DUMB");
        struct drm_mode_map_dumb m = {.handle = d.handle};
        if (xioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &m)) return die("MAP_DUMB");
        px[i] = mmap(0, d.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, m.offset);
        if (px[i] == MAP_FAILED) return die("mmap");
        pitch = d.pitch;
        struct drm_mode_fb_cmd2 f = {.width = w, .height = h, .pixel_format = DRM_FORMAT_XRGB8888, .handles = {d.handle}, .pitches = {pitch}};
        if (xioctl(fd, DRM_IOCTL_MODE_ADDFB2, &f)) return die("ADDFB2");
        fb[i] = f.fb_id;
    }

    struct drm_mode_get_plane_res pr = {.plane_id_ptr = (uintptr_t)planes, .count_planes = MAXN};
    if (xioctl(fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr)) return die("GETPLANERESOURCES");
    uint32_t plane = 0, base = 0, base_fb = 0;
    for (unsigned i = 0; i < pr.count_planes && i < MAXN; i++) {
        uint32_t fmts[128];
        struct drm_mode_get_plane g = {.plane_id = planes[i], .format_type_ptr = (uintptr_t)fmts, .count_format_types = 128};
        if (xioctl(fd, DRM_IOCTL_MODE_GETPLANE, &g)) continue;
        if (g.crtc_id == crtc.crtc_id && g.fb_id) { base = planes[i]; base_fb = g.fb_id; }
        int xr = 0;
        for (unsigned k = 0; k < g.count_format_types && k < 128; k++) xr |= fmts[k] == DRM_FORMAT_XRGB8888;
        if (!g.crtc_id && !g.fb_id && (g.possible_crtcs & (1u << ci)) && xr) plane = planes[i];
    }
    if (!plane || !base) { fprintf(stderr, "no spare layer, or can't find the MPC's\n"); return 1; }

    int mpc = borrow(pid);
    if (mpc < 0) return die("borrow display connection");
    struct sigaction sa = {.sa_handler = on_sig};
    sigaction(SIGINT, &sa, 0); sigaction(SIGTERM, &sa, 0); sigaction(SIGHUP, &sa, 0); sigaction(SIGPIPE, &sa, 0); sigaction(SIGALRM, &sa, 0);
    alarm(total + 10);
    fprintf(stderr, "%s %ux%u, layer %u over %u, %d frames\n", argv[1], w, h, plane, base, n);

    int rc = 0, back = 0, lit = 0;
    long at = 0;
    for (int a = 4; a < argc && !stop && !rc; a++) {
        int fps, secs;
        sscanf(argv[a], "%d:%d", &fps, &secs);
        double t0 = now(), step = 1000.0 / fps, copy = 0, copymax = 0, set = 0, setmax = 0;
        int done = 0, late = 0, flips = 0;
        for (long k = 0; k < (long)fps * secs && !stop; k++, at++) {
            double due = t0 + k * step;
            if (now() > due + step) { late++; continue; } /* too late: drop it */
            double c0 = now();
            const uint8_t *src = film + frame * (at % n);
            if (pitch == w * 4) memcpy(px[back], src, frame);
            else for (uint32_t y = 0; y < h; y++) memcpy(px[back] + (size_t)y * pitch, src + (size_t)y * w * 4, w * 4);
            double c = now() - c0;
            copy += c; if (c > copymax) copymax = c;
            sleep_until(due + step); /* same deadline for every frame, so copy time doesn't cause jitter */
            if (kill(pid, 0)) { rc = die("MPC app is gone"); break; }
            if (show) {
                struct drm_mode_set_plane on = {.plane_id = plane, .crtc_id = crtc.crtc_id, .fb_id = fb[back], .crtc_w = w, .crtc_h = h, .src_w = w << 16, .src_h = h << 16};
                double s0 = now();
                if (xioctl(mpc, DRM_IOCTL_MODE_SETPLANE, &on)) { rc = die("SETPLANE"); break; }
                double s = now() - s0;
                lit = 1;
                set += s; if (s > setmax) setmax = s;
                if (s > SLOW_MS) { fprintf(stderr, "update took %.0f ms, stopping\n", s); rc = 1; break; }
            }
            back ^= 1;
            done++;
            struct drm_mode_get_plane g = {.plane_id = base};
            if (!xioctl(fd, DRM_IOCTL_MODE_GETPLANE, &g) && g.fb_id != base_fb) { flips++; base_fb = g.fb_id; }
        }
        double el = (now() - t0) / 1000;
        fprintf(stderr, "stage %2d fps: %d shown, %d dropped, %.1f fps real | copy avg %.1f max %.1f ms | update avg %.1f max %.1f ms | MPC redraws seen %d\n",
                fps, done, late, done / el, done ? copy / done : 0, copymax, done ? set / done : 0, setmax, flips);
    }
    if (lit) {
        struct drm_mode_set_plane off = {.plane_id = plane};
        if (xioctl(mpc, DRM_IOCTL_MODE_SETPLANE, &off)) rc = die("SETPLANE off (closing removes it)");
        else fprintf(stderr, "layer off\n");
    }
    close(mpc);
    if (stop) { fprintf(stderr, "stopped early\n"); rc = 1; }
    return rc;
}

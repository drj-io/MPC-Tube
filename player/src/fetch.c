/* The stage's side of Download from YouTube. One thread starts mpctube-get when the button is tapped, tells it which folder is in
 * use, and reads what it says (get.c explains the lines). It writes that into the shared memory for the plugin.
 * mpctube-get is a program of its own because it talks to the network: if it fails, the picture goes on. */
#define _GNU_SOURCE
#include "fetch.h"
#include "mixer.h"
#include "qrcodegen.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static struct tube_link *L;
static char program[1200], content[1200], home[1200];
static int wake[2] = {-1, -1};
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; /* guards the next few */
static char folder[TUBE_PATH];
static int taps, folder_new;
static uint8_t code[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
static unsigned code_now, codes;
static int playing;
static double code_until;   /* when the code stops waiting for a phone (ms). 0: no code is up. The thread's own */
static double code_wait = 90000.0;   /* a code you are looking at is scanned in seconds, so after this it is only in the way */
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void nudge(void) { if (wake[1] >= 0 && write(wake[1], "x", 1) < 0) { /* it's full, so the thread will wake anyway */ } }

void fetch_tap(void) { pthread_mutex_lock(&mu); taps++; pthread_mutex_unlock(&mu); nudge(); }
void fetch_folder(const char *path) {
    pthread_mutex_lock(&mu);
    int new = strcmp(folder, path) != 0;
    if (new) { snprintf(folder, sizeof folder, "%s", path); folder_new = 1; }
    pthread_mutex_unlock(&mu);
    if (new) nudge();
}
void fetch_playing(int yes) { if (__atomic_exchange_n(&playing, yes, __ATOMIC_RELAXED) != yes) nudge(); }
unsigned fetch_code(void) { return __atomic_load_n(&code_now, __ATOMIC_ACQUIRE); }

static void set_code(const char *text) { /* 0: take it away */
    static uint8_t temp[qrcodegen_BUFFER_LEN_FOR_VERSION(6)], new[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
    int ok = text && qrcodegen_encodeText(text, temp, new, qrcodegen_Ecc_LOW, 1, 6, qrcodegen_Mask_AUTO, true);
    pthread_mutex_lock(&mu);
    if (ok) memcpy(code, new, sizeof code);
    __atomic_store_n(&code_now, ok ? ++codes : 0, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&mu);
}
void fetch_paint(const struct surface *s, int w, int h, int turn) {
    int dark[3], light[3];
    rgb_to_yuv(0x140A1A, &dark[0], &dark[1], &dark[2]);     /* plum on champagne: a phone wants dark on light */
    rgb_to_yuv(0xFFE9F3, &light[0], &light[1], &light[2]);
    pthread_mutex_lock(&mu);
    int size = qrcodegen_getSize(code), step = (w < h ? w : h) / (size + 8), x0 = (w - size * step) / 2, y0 = (h - size * step) / 2;
    /* The code goes in the middle, with four squares of room around it, turned the way the MPC draws its screen */
#define DARK(x, y) ((x) >= x0 && (y) >= y0 && qrcodegen_getModule(code, turn == 3 ? size - 1 - ((y) - y0) / step : ((y) - y0) / step, turn == 3 ? ((x) - x0) / step : size - 1 - ((x) - x0) / step))
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) s->y[(size_t)y * s->pitch + (size_t)x] = (uint8_t)(DARK(x, y) ? dark[0] : light[0]);
    for (int y = 0; y < h / 2; y++) for (int x = 0; x < w / 2; x++) {
        const int *c = DARK(x * 2, y * 2) ? dark : light;
        s->uv[(size_t)y * s->pitch + (size_t)x * 2] = (uint8_t)c[1]; s->uv[(size_t)y * s->pitch + (size_t)x * 2 + 1] = (uint8_t)c[2];
    }
#undef DARK
    pthread_mutex_unlock(&mu);
}

static struct tube_fetch f; /* only the thread uses these */
static pid_t child;
static int to = -1, from = -1;
static void tell(void) { tube_write(&L->fetch_seq, &L->fetch, &f, sizeof f); }
static void failed(const char *why) {
    f.open = 0; f.address[0] = 0; f.state = TUBE_FETCH_FAILED; f.waiting = 0;
    snprintf(f.say, sizeof f.say, "%s", why);
    set_code(0); code_until = 0; tell();
}
static int in_memory(const char *path) { /* a copy, for drives that don't allow running programs */
#ifdef __linux__
    int a = open(path, O_RDONLY | O_CLOEXEC), b = memfd_create("mpctube-get", MFD_CLOEXEC);
    char buf[1 << 14];
    ssize_t n = -1;
    while (a >= 0 && b >= 0 && (n = read(a, buf, sizeof buf)) > 0) if (write(b, buf, (size_t)n) != n) { n = -1; break; }
    if (a >= 0) close(a);
    if (n < 0 && b >= 0) { close(b); b = -1; }
    return b;
#else
    (void)path;
    return -1;
#endif
}
static int start(void) {
    int in[2], out[2];
    if (pipe(in)) return -1;
    if (pipe(out)) { close(in[0]); close(in[1]); return -1; }
    int ends[4] = {in[0], in[1], out[0], out[1]};
    for (int i = 0; i < 4; i++) fcntl(ends[i], F_SETFD, FD_CLOEXEC);
    posix_spawn_file_actions_t a;
    posix_spawn_file_actions_init(&a);
    posix_spawn_file_actions_adddup2(&a, in[0], 0);
    posix_spawn_file_actions_adddup2(&a, out[1], 1);
    char *argv[] = {"mpctube-get", content, home, 0}, path[] = "PATH=/usr/bin:/bin", dry[1200], *env[] = {path, 0, 0};
    if (getenv("MPCTUBE_DRY")) { snprintf(dry, sizeof dry, "MPCTUBE_DRY=%s", getenv("MPCTUBE_DRY")); env[1] = dry; }
    posix_spawnattr_t at; /* the stage has its own ideas about signals */
    sigset_t none, all;
    posix_spawnattr_init(&at);
    sigemptyset(&none); sigemptyset(&all);
    sigaddset(&all, SIGPIPE); sigaddset(&all, SIGTERM); sigaddset(&all, SIGINT); sigaddset(&all, SIGHUP);
    posix_spawnattr_setsigmask(&at, &none); posix_spawnattr_setsigdefault(&at, &all);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    int e = posix_spawn(&child, program, &a, &at, argv, env);
    if (e == EACCES) {
        int m = in_memory(program);
        char self[32];
        snprintf(self, sizeof self, "/proc/self/fd/%d", m);
        if (m >= 0) { e = posix_spawn(&child, self, &a, &at, argv, env); close(m); }
    }
    posix_spawn_file_actions_destroy(&a);
    posix_spawnattr_destroy(&at);
    close(in[0]); close(out[1]);
    if (e) { fprintf(stderr, "can't start %s: %s\n", program, strerror(e)); close(in[1]); close(out[0]); child = 0; return -1; }
    to = in[1]; from = out[0];
    fcntl(to, F_SETFL, O_NONBLOCK); fcntl(from, F_SETFL, O_NONBLOCK);
    return 0;
}
static void gone(void) {
    if (to >= 0) close(to);
    if (from >= 0) close(from);
    to = from = -1;
    int st = 0;
    if (child > 0) waitpid(child, &st, 0);
    child = 0;
    if (st) fprintf(stderr, "mpctube-get stopped with %d\n", st);
    if (f.open || f.state == TUBE_FETCH_LOOKING || f.state == TUBE_FETCH_GETTING) failed("The downloader stopped");
}
static void say(const char *what, const char *more) {
    char s[TUBE_PATH + 8];
    int n = snprintf(s, sizeof s, "%s%s\n", what, more);
    if (to >= 0 && n > 0 && n < (int)sizeof s && write(to, s, (size_t)n) != n) fprintf(stderr, "mpctube-get isn't listening\n");
}
static void heard(char *s) {
    if (s[0] == 'A') {
        f.open = s[1] != 0;
        snprintf(f.address, sizeof f.address, "%s", !strncmp(s + 1, "http://", 7) ? s + 8 : "");
        set_code(f.open ? s + 1 : 0);
        code_until = f.open ? now() + code_wait : 0;
        tell();
    } else if (s[0] == 'S') {   /* a phone has loaded the page, so the code has done its job and comes off the screen */
        set_code(0);
        code_until = 0;
    } else if (s[0] == 'J') {
        unsigned state, percent, waiting;
        int at = 0;
        if (sscanf(s + 1, "%u %u %u %n", &state, &percent, &waiting, &at) < 3 || !at) return;
        f.state = state; f.percent = percent; f.waiting = waiting;
        size_t n = strlen(s + 1 + at);
        if (n >= sizeof f.say) { n = sizeof f.say - 1; while (n && ((unsigned char)s[1 + at + n] & 0xC0) == 0x80) n--; }
        memset(f.say, 0, sizeof f.say);
        memcpy(f.say, s + 1 + at, n);
        tell();
    }
}
static void *run(void *x) {
    (void)x;
    sigset_t pipes; /* or writing to a downloader that just stopped would stop the stage too */
    sigemptyset(&pipes); sigaddset(&pipes, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipes, 0);
    static char in[1024];
    int n = 0, was_playing = -1;
    for (;;) {
        struct pollfd p[2] = {{wake[0], POLLIN, 0}, {from, POLLIN, 0}};
        double left = code_until ? code_until - now() : -1;
        if (poll(p, 2, code_until ? (int)(left > 0 ? left : 0) : -1) < 0) continue;
        if (code_until && now() >= code_until) { set_code(0); code_until = 0; }   /* no phone came: it is only in the way now */
        if (p[0].revents) { char junk[64]; while (read(wake[0], junk, sizeof junk) > 0) {} }
        if (from >= 0 && p[1].revents) {
            ssize_t r = read(from, in + n, sizeof in - 1 - (size_t)n);
            if (r > 0) {
                char *s = in, *e;
                n += (int)r; in[n] = 0;
                while ((e = strchr(s, '\n'))) { *e = 0; heard(s); s = e + 1; }
                n -= (int)(s - in);
                memmove(in, s, (size_t)n + 1);
                if (n >= (int)sizeof in - 1) n = 0;
            } else if (!r || (errno != EAGAIN && errno != EINTR)) { gone(); n = 0; }
        }
        char now[TUBE_PATH];
        pthread_mutex_lock(&mu);
        int tapped = taps & 1, new = folder_new;
        taps = 0; folder_new = 0;
        memcpy(now, folder, sizeof now);
        pthread_mutex_unlock(&mu);
        if (strchr(now, '\n')) now[0] = 0;
        int fresh = 0;
        if (tapped && !f.open && child <= 0) {
            if (start()) { failed("Can't start the downloader"); continue; }
            fresh = 1; f.state = TUBE_FETCH_NONE; f.say[0] = 0;
            tell();
        }
        if (child <= 0) continue;
        int play = __atomic_load_n(&playing, __ATOMIC_RELAXED);
        if (fresh || new) say("F", now);
        if (fresh || play != was_playing) { say("P", play ? "1" : "0"); was_playing = play; }
        if (tapped) say(f.open ? "C" : "O", "");
    }
    return 0;
}

int fetch_open(struct tube_link *l, const char *c, const char *h) {
    L = l;
    snprintf(content, sizeof content, "%s", c);
    snprintf(home, sizeof home, "%s", h);
    snprintf(program, sizeof program, "%smpctube-get", c);
    if (getenv("MPCTUBE_DRY") && getenv("MPCTUBE_CODE_WAIT")) code_wait = atof(getenv("MPCTUBE_CODE_WAIT"));   /* for the tests */
    tell(); /* a stage before us may have left something */
    if (pipe(wake)) return -1;
    for (int i = 0; i < 2; i++) { fcntl(wake[i], F_SETFD, FD_CLOEXEC); fcntl(wake[i], F_SETFL, O_NONBLOCK); }
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 1 << 18);
    return pthread_create(&t, &a, run, 0) ? -1 : 0;
}

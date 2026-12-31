/* Three threads, all of them slower than the picture and none of them in its way:
 *   shelf   looks after the pads: finds each file, opens its ready copy, unpacks the first pictures
 *   copier  makes ready copies, one at a time, at the lowest priority, and pauses while a video plays
 *   browser reads folders for the VIDEOS page
 * One lock (mu) guards the shelf. Nobody holds it while touching a file. */
#define _GNU_SOURCE
#include "library.h"
#include "sound.h"
#include "fetch.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libavformat/avformat.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#define SPARE_MB 700              /* always leave the MPC at least this much memory */
#define HEADS_MB 1200             /* and never use more than this for first pictures */
#define COPIES_MAX (20ll << 30)   /* all ready copies together */
#define DRIVE_SPARE (2ll << 30)   /* never fill a drive */
#define COPY_VERSION 2            /* change this when ready copies change, and old ones are made again */
#define PATHS 1200

static struct library_setup S;
static struct tube_link *L;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t nudge = PTHREAD_COND_INITIALIZER; /* there may be something to copy */
static int playing;
static char copies[PATHS];

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void nap(int ms) { nanosleep(&(struct timespec){ms / 1000, ms % 1000 * 1000000L}, 0); }
void library_playing(int yes) { __atomic_store_n(&playing, yes, __ATOMIC_RELAXED); }
long library_free_mb(void) {
#ifdef __linux__
    long kb = -1;
    char line[128];
    FILE *f = fopen("/proc/meminfo", "re");
    if (!f) return -1;
    while (fgets(line, sizeof line, f) && sscanf(line, "MemAvailable: %ld", &kb) != 1) {}
    fclose(f);
    return kb < 0 ? -1 : kb / 1024;
#else
    return 8192;
#endif
}

/* ---------------------------------------------------------------- the shelf */
struct reel {
    char path[TUBE_PATH];
    int state, percent;           /* TUBE_PAD_... */
    int refs;                     /* videos playing from it, or threads busy with it */
    int wanted;                   /* some pad uses it */
    int always;                   /* the built-in scenes and the loading pictures: ready before anyone hits a pad */
    struct ready ready;           /* open while state is READY */
    char copy[PATHS];
    uint32_t about_ms;            /* how long the file says it is, until there's a copy to count */
    double again;                 /* when to look for a missing file once more */
};
static struct reel *reels[TUBE_NOTES + 8];
static struct { struct tube_pad pad; uint32_t seq; struct reel *reel; AVFrame *head[HEAD]; int tried; } slots[TUBE_NOTES];
static int heads_mb;

static void heads_drop(int n) {
    for (int i = 0; i < HEAD; i++) if (slots[n].head[i]) { heads_mb -= 2; av_frame_free(&slots[n].head[i]); }
    slots[n].tried = 0;
}
static void reel_sweep(void) { /* mu held */
    for (unsigned i = 0; i < sizeof reels / sizeof *reels; i++) {
        struct reel *r = reels[i];
        if (!r || r->wanted || r->refs) continue;
        ready_close(&r->ready);
        free(r);
        reels[i] = 0;
    }
}
static struct reel *reel_for(const char *path) { /* mu held */
    int spare = -1;
    for (unsigned i = 0; i < sizeof reels / sizeof *reels; i++) {
        if (reels[i] && !strcmp(reels[i]->path, path)) return reels[i];
        if (!reels[i] && spare < 0) spare = (int)i;
    }
    struct reel *r = spare < 0 ? 0 : calloc(1, sizeof *r);
    if (!r) return 0;
    snprintf(r->path, sizeof r->path, "%s", path);
    r->state = TUBE_PAD_LOOKING;
    r->ready.fd = -1;
    return reels[spare] = r;
}
/* the pictures a pad plays */
static void range(const struct tube_how *h, const struct ready *r, uint32_t *in, uint32_t *out) {
    uint32_t n = r->head.frames;
    double ms = r->head.frame_ms;
    double a = round(h->in_ms / ms), b = h->out_ms ? round(h->out_ms / ms) : n;
    *in = a >= n ? n - 1 : (uint32_t)a;
    *out = b > n ? n : b <= *in ? *in + 1 : (uint32_t)b;
}
/* Where a repeat starts: Loop length is how much of the trim one time round plays, counted back from the stop. The
 * first time through always plays the whole trim; after that it goes round this shorter piece at its end. */
static uint32_t loop_from(const struct tube_how *h, const struct ready *r, uint32_t in, uint32_t out) {
    double back = h->loop_ms ? round(h->loop_ms / r->head.frame_ms) : 0;
    if (!h->loop_ms || back >= (double)(out - in)) return in;
    return back < 1 ? out - 1 : out - (uint32_t)back;
}
static struct reel *demo, *card;
static void tell_pads(void) { /* mu held */
    if (demo) tube_set(&L->demo, (uint32_t)demo->state);
    for (int n = 0; n < TUBE_NOTES; n++) {
        struct reel *r = slots[n].reel;
        uint32_t v = !r ? TUBE_PAD_NONE : (uint32_t)r->state | (uint32_t)(r->state == TUBE_PAD_COPYING ? r->percent : 0) << 8;
        if (r && r->state == TUBE_PAD_READY) {
            tube_set(&L->frame_us[n], (uint32_t)(r->ready.head.frame_ms * 1e3 + .5));
            tube_set(&L->length_ms[n], (uint32_t)(r->ready.head.frames * r->ready.head.frame_ms + .5));
        } else if (r && r->about_ms && (r->state == TUBE_PAD_QUEUED || r->state == TUBE_PAD_COPYING)) {
            tube_set(&L->frame_us[n], 33333);
            tube_set(&L->length_ms[n], r->about_ms); /* so its start and stop can be set already */
        } else tube_set(&L->length_ms[n], 0);
        if (tube_get(&L->info[n]) != v) tube_set(&L->info[n], v);
    }
}
static int same_start(const struct tube_how *a, const struct tube_how *b) {
    return a->in_ms == b->in_ms && a->out_ms == b->out_ms && (a->speed < 0) == (b->speed < 0);
}
static void take_pads(void) { /* what changed in the plugin */
    static struct tube_pad p; /* only this thread */
    for (int n = 0; n < TUBE_NOTES; n++) {
        uint32_t seq;
        if (tube_get(&L->pads[n].seq) == slots[n].seq || !tube_read(&L->pads[n].seq, &p, &L->pads[n].pad, sizeof p, &seq)) continue;
        p.path[TUBE_PATH - 1] = 0;
        pthread_mutex_lock(&mu);
        int same = !strcmp(p.path, slots[n].pad.path);
        if (!same || !same_start(&p.how, &slots[n].pad.how)) heads_drop(n);
        slots[n].pad = p; slots[n].seq = seq;
        if (!same) slots[n].reel = p.path[0] ? reel_for(p.path) : 0;
        pthread_mutex_unlock(&mu);
    }
    pthread_mutex_lock(&mu);
    for (unsigned i = 0; i < sizeof reels / sizeof *reels; i++) if (reels[i]) reels[i]->wanted = reels[i]->always;
    for (int n = 0; n < TUBE_NOTES; n++) if (slots[n].reel) slots[n].reel->wanted = 1;
    reel_sweep();
    tell_pads();
    pthread_mutex_unlock(&mu);
}

/* a copy's name says which file it was made from, and which version of it */
static uint64_t fnv(uint64_t h, const void *p, size_t n) { for (const uint8_t *b = p; n--; b++) h = (h ^ *b) * 1099511628211ull; return h; }
static int is_copy(const char *name) { return strlen(name) == 21 && strspn(name, "0123456789abcdef") == 16 && !strcmp(name + 16, ".tube"); }
static void real_path(const char *path, char *to, size_t size) {
    size_t d = strlen(TUBE_DEMO);
    if (!strncmp(path, TUBE_DEMO, d) && !strchr(path + d, '/')) snprintf(to, size, "%s%s", S.content, path + d);
    else snprintf(to, size, "%s", path);
}
/* Where the file is now. A card with another name, or files moved together: try the folder in use as well. */
static int find(const char *path, char *to, size_t size, struct stat *st) {
    real_path(path, to, size);
    if (!stat(to, st) && S_ISREG(st->st_mode)) return 0;
    const char *name = strrchr(path, '/');
    static struct tube_view v; /* only the shelf thread */
    if (!name || !tube_read(&L->view_seq, &v, &L->view, sizeof v, 0) || !v.folder[0]) return -1;
    snprintf(to, size, "%s%s", v.folder, name);
    return !stat(to, st) && S_ISREG(st->st_mode) ? 0 : -1;
}
static double length_of(const char *path);
static void settle(struct reel *r) { /* LOOKING or MISSING: work out where it stands. The caller holds a ref */
    char from[PATHS], copy[PATHS];
    struct stat st;
    struct ready ready = {.fd = -1};
    int state = TUBE_PAD_MISSING;
    if (!find(r->path, from, sizeof from, &st)) {
        int ours = r->always; /* the built-in videos get a new date with every update of the plugin, but they're the same videos */
        uint64_t h = fnv(14695981039346656037ull, ours ? r->path : from, strlen(ours ? r->path : from));
        char beside[PATHS];
        struct stat snd;   /* the sound a download keeps beside the video (sound.h) counts too, so adding or losing it makes the copy again */
        int has_sound = !sound_beside(from, beside, sizeof beside) && !stat(beside, &snd) && S_ISREG(snd.st_mode);
        int64_t what[6] = {st.st_size, ours ? 0 : st.st_mtime, S.turn, COPY_VERSION, has_sound ? snd.st_size : 0, has_sound ? snd.st_mtime : 0};
        h = fnv(h, what, sizeof what);
        snprintf(copy, sizeof copy, "%s/%016llx.tube", copies, (unsigned long long)h);
        if (!ready_open(&ready, copy)) { state = TUBE_PAD_READY; utimensat(AT_FDCWD, copy, 0, 0); } /* used today: the oldest go first */
        else state = TUBE_PAD_QUEUED;
    }
    double secs = state == TUBE_PAD_QUEUED && !r->always ? length_of(from) : 0;
    pthread_mutex_lock(&mu);
    if (state == TUBE_PAD_QUEUED) snprintf(r->copy, sizeof r->copy, "%s", copy);
    r->about_ms = secs > 0 ? (uint32_t)(secs * 1000) : 0;
    if (state == TUBE_PAD_READY) r->ready = ready;
    r->state = state;
    r->again = now() + 3000;
    if (state == TUBE_PAD_QUEUED) pthread_cond_signal(&nudge);
    tell_pads();
    pthread_mutex_unlock(&mu);
}
/* Up to version 0.2.2, every update left one more copy of the built-in scenes behind. Same size and same start: the same video */
static void drop_twins(void) {
    char mine[PATHS];
    struct stat a, b;
    pthread_mutex_lock(&mu);
    int fd = demo && demo->state == TUBE_PAD_READY && !fstat(demo->ready.fd, &a) ? dup(demo->ready.fd) : -1;
    pthread_mutex_unlock(&mu);
    DIR *d = fd < 0 ? 0 : opendir(copies);
    for (struct dirent *e; d && (e = readdir(d));) {
        uint8_t x[4096], y[4096];
        if (!is_copy(e->d_name)) continue;
        snprintf(mine, sizeof mine, "%.900s/%s", copies, e->d_name);
        int other = open(mine, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (other < 0) continue;
        if (!fstat(other, &b) && b.st_size == a.st_size && b.st_ino != a.st_ino && pread(fd, x, sizeof x, 0) == sizeof x && pread(other, y, sizeof y, 0) == sizeof y && !memcmp(x, y, sizeof x)
            && pread(fd, x, sizeof x, a.st_size - 4096) == sizeof x && pread(other, y, sizeof y, a.st_size - 4096) == sizeof y && !memcmp(x, y, sizeof x)) {
            fprintf(stderr, "an old copy of the built-in scenes: %s\n", e->d_name);
            unlink(mine);
        }
        close(other);
    }
    if (d) closedir(d);
    if (fd >= 0) close(fd);
}
static void first_pictures(struct unpacker *u, int n) {
    pthread_mutex_lock(&mu);
    struct reel *r = slots[n].reel;
    uint32_t seq = slots[n].seq, in, out;
    struct tube_how how = slots[n].pad.how;
    int go = r && r->state == TUBE_PAD_READY && !slots[n].tried && heads_mb < HEADS_MB;
    if (go) { r->refs++; slots[n].tried = 1; }
    pthread_mutex_unlock(&mu);
    if (!go) return;
    range(&how, &r->ready, &in, &out);
    for (int i = 0; i < HEAD && in + i < out; i++) {
        long mb = library_free_mb();
        if (mb >= 0 && mb < SPARE_MB) break;
        if (unpacker_get(u, &r->ready, how.speed < 0 ? out - 1 - i : in + i)) break;
        AVFrame *f = av_frame_alloc();
        if (!f) break;
        av_frame_move_ref(f, u->pic);
        pthread_mutex_lock(&mu);
        int still = slots[n].seq == seq && slots[n].reel == r && !slots[n].head[i];
        if (still) { slots[n].head[i] = f; heads_mb += 2; }
        pthread_mutex_unlock(&mu);
        if (!still) { av_frame_free(&f); break; }
    }
    pthread_mutex_lock(&mu); r->refs--; pthread_mutex_unlock(&mu);
}
static void *shelf(void *x) {
    (void)x;
    struct unpacker u;
    int can = !unpacker_open(&u);
    uint32_t rev = tube_get(&L->pads_rev) - 1;
    int tidy = 0;
    for (;; nap(15)) {
        uint32_t r2 = tube_get(&L->pads_rev);
        if (r2 != rev) { rev = r2; take_pads(); }
        for (unsigned i = 0; i < sizeof reels / sizeof *reels; i++) {
            pthread_mutex_lock(&mu);
            struct reel *r = reels[i];
            int go = r && r->wanted && (r->state == TUBE_PAD_LOOKING || ((r->state == TUBE_PAD_MISSING || r->state == TUBE_PAD_FULL) && now() > r->again));
            if (go) r->refs++;
            pthread_mutex_unlock(&mu);
            if (!go) continue;
            settle(r);
            pthread_mutex_lock(&mu); r->refs--; pthread_mutex_unlock(&mu);
        }
        if (can) for (int n = 0; n < TUBE_NOTES; n++) first_pictures(&u, n);
        if (!tidy && tube_get(&L->demo) == TUBE_PAD_READY) { tidy = 1; drop_twins(); }
    }
    return 0;
}

/* ---------------------------------------------------------------- the copier */
static int copying(double done, void *ctx) {
    struct reel *r = ctx;
    static int slow = -1; /* tests: a file "slow" next to the pretend screen says how many ms each picture of a pad's video takes, so there's time to see it loading */
    if (slow < 0) {
        FILE *f = getenv("MPCTUBE_DRY") ? fopen("slow", "r") : 0;
        if (!f || fscanf(f, "%d", &slow) != 1 || slow < 0) slow = 0;
        if (f) fclose(f);
    }
    if (slow && !r->always) nap(slow);
    pthread_mutex_lock(&mu);
    int stop = !r->wanted;
    if (r->percent != (int)(done * 99)) { r->percent = (int)(done * 99); tell_pads(); }
    pthread_mutex_unlock(&mu);
    while (!stop && __atomic_load_n(&playing, __ATOMIC_RELAXED)) nap(20);
    return stop;
}
static int64_t room(void) { struct statvfs v; return statvfs(copies, &v) ? -1 : (int64_t)v.f_bavail * (int64_t)v.f_frsize; }
/* Oldest first, and only files with our kind of name in our own folder. Never one that a pad is using. */
static void make_room(void) {
    for (int guard = 0; guard < 1000; guard++) {
        DIR *d = opendir(copies);
        if (!d) return;
        int64_t total = 0;
        char oldest[PATHS] = "";
        time_t when = 0;
        for (struct dirent *e; (e = readdir(d));) {
            char path[PATHS + 300];
            struct stat st;
            if (!is_copy(e->d_name)) continue;
            snprintf(path, sizeof path, "%s/%s", copies, e->d_name);
            if (strlen(path) >= PATHS || lstat(path, &st) || !S_ISREG(st.st_mode)) continue;
            total += st.st_size;
            int used = 0;
            pthread_mutex_lock(&mu);
            for (unsigned i = 0; i < sizeof reels / sizeof *reels; i++) used |= reels[i] && !strcmp(reels[i]->copy, path);
            struct stat open;
            for (unsigned i = 0; i < sizeof reels / sizeof *reels; i++)
                used |= reels[i] && reels[i]->ready.fd >= 0 && !fstat(reels[i]->ready.fd, &open) && open.st_ino == st.st_ino && open.st_dev == st.st_dev;
            pthread_mutex_unlock(&mu);
            if (!used && (!oldest[0] || st.st_mtime < when)) { when = st.st_mtime; memcpy(oldest, path, strlen(path) + 1); }
        }
        closedir(d);
        if ((total < COPIES_MAX && room() > DRIVE_SPARE) || !oldest[0]) return;
        fprintf(stderr, "making room: %s\n", oldest);
        if (unlink(oldest)) return;
    }
}
static void *copier(void *x) {
    (void)x;
#ifdef __linux__
    sched_setscheduler(0, SCHED_IDLE, &(struct sched_param){0}); /* its helper threads inherit this */
    setpriority(PRIO_PROCESS, 0, 19);
#endif
    pthread_mutex_lock(&mu);
    for (;;) {
        struct reel *r = 0;
        for (unsigned i = 0; i < sizeof reels / sizeof *reels && !r; i++) if (reels[i] && reels[i]->wanted && reels[i]->state == TUBE_PAD_QUEUED) r = reels[i];
        if (!r) { pthread_cond_wait(&nudge, &mu); continue; }
        r->refs++; r->state = TUBE_PAD_COPYING; r->percent = 0;
        tell_pads();
        char copy[PATHS], from[PATHS];
        snprintf(copy, sizeof copy, "%s", r->copy);
        real_path(r->path, from, sizeof from);
        pthread_mutex_unlock(&mu);

        struct stat st;
        if (stat(from, &st)) { /* it was found in the folder in use instead (see find) */
            static struct tube_view v;
            const char *name = strrchr(r->path, '/');
            if (name && tube_read(&L->view_seq, &v, &L->view, sizeof v, 0)) snprintf(from, sizeof from, "%s%s", v.folder, name);
        }
        make_room();
        int64_t left = room();
        struct ready_cost c = {0};
        int bad = !copies[0] ? -1 : left < DRIVE_SPARE ? 2 : ready_make(from, copy, S.turn, 3, copying, r, &c);
        if (bad && bad != 1 && bad != 2 && room() < DRIVE_SPARE / 2) bad = 2;
        if (!bad) fprintf(stderr, "copy made: %ld pictures in %.1f s\n", c.out, c.total_ms / 1e3);
        else if (bad != 1) fprintf(stderr, "no copy of %s\n", from);

        pthread_mutex_lock(&mu);
        r->state = !bad || bad == 1 ? TUBE_PAD_LOOKING : bad == 2 ? TUBE_PAD_FULL : TUBE_PAD_FAILED; /* LOOKING: the shelf opens it */
        if (stat(from, &st) && r->state == TUBE_PAD_FAILED) r->state = TUBE_PAD_MISSING; /* the drive was pulled out */
        r->copy[0] = 0;
        r->again = now() + 3000;
        r->refs--;
        tell_pads();
    }
    return 0;
}

int library_cue(int note, struct cue *c) {
    memset(c, 0, sizeof *c);
    if (note < 0 || note >= TUBE_NOTES) return -1;
    pthread_mutex_lock(&mu);
    struct reel *r = slots[note].reel;
    const struct tube_how *h = &slots[note].pad.how;
    c->seq = slots[note].seq;
    int ok = r && r->state == TUBE_PAD_READY;
    if (ok) {
        r->refs++;
        c->reel = r; c->ready = &r->ready; c->frame_ms = r->ready.head.frame_ms;
        range(h, &r->ready, &c->in, &c->out);
        c->loop_in = loop_from(h, &r->ready, c->in, c->out);
        c->bounce = h->bounce != 0; c->backwards = h->speed < 0 && !c->bounce;
        c->speed = fmin(8, fmax(.05, tube_rate(tube_tune_clamp(h->tune))));   /* cents, not the percent: see tube_link.h */
        c->style = h->style; c->layer = h->layer; c->group = h->group; c->look = h->look; c->hue = h->hue;
        c->loops = h->style == TUBE_STYLE_HELD ? 0 : h->loops;
        c->sound = h->sound;
        if (S.turn == 3) { c->look.pos_x = (int8_t)-c->look.pos_x; c->look.pos_y = (int8_t)-c->look.pos_y; } /* the mixer thinks in the XL's direction */
        for (int i = 0; i < HEAD; i++) if (slots[note].head[i]) c->head[i] = av_frame_clone(slots[note].head[i]);
    }
    pthread_mutex_unlock(&mu);
    return ok ? 0 : -1;
}
int library_card(int note, struct cue *c) {
    if (!library_cue(note, c)) return 0;
    if (note < 0 || note >= TUBE_NOTES) return -1;
    pthread_mutex_lock(&mu);
    struct reel *r = slots[note].reel;
    int ok = card && card->state == TUBE_PAD_READY && r && (r->state == TUBE_PAD_LOOKING || r->state == TUBE_PAD_QUEUED || r->state == TUBE_PAD_COPYING);
    if (ok) {
        card->refs++;
        c->reel = card; c->ready = &card->ready; c->frame_ms = card->ready.head.frame_ms;
        c->in = 0; c->out = card->ready.head.frames; c->loop_in = 0;
        c->speed = 1; c->style = TUBE_STYLE_ONCE;
        c->look = tube_how_plain().look;
        c->card = &L->info[note];
    }
    pthread_mutex_unlock(&mu);
    return ok ? 0 : -1;
}
void library_done(struct cue *c) {
    if (!c->reel) return;
    for (int i = 0; i < HEAD; i++) av_frame_free(&c->head[i]);
    pthread_mutex_lock(&mu);
    c->reel->refs--;
    pthread_mutex_unlock(&mu);
    memset(c, 0, sizeof *c);
}

/* ---------------------------------------------------------------- the browser */
enum { UP = 2 };
struct entry { int folder; double secs; char *name, *path; }; /* folder: 0, 1 or UP. secs: 0 not looked at yet, -1 can't be played */
static struct entry *list;
static int count, room_for, first, start = -1; /* start: where the wheel starts, -1 for the buttons above the list */
/* Only the browser thread below changes this, and the stage's own thread reads it through library_browsing, so it is
 * written and read as one. 1 while the list shows the drives or a folder's contents. */
static int browsing;
static void browse(int yes) { __atomic_store_n(&browsing, yes, __ATOMIC_RELAXED); }
/* 1 while the Download from YouTube view is not what the page is showing. The phone's code comes off the screen then:
 * it belongs to that view, and whatever was behind it is back. The download itself carries on. */
int library_browsing(void) { return __atomic_load_n(&browsing, __ATOMIC_RELAXED) != 0; }
static uint32_t opened, jumped;
static char here[TUBE_PATH], folder[TUBE_PATH], pick[TUBE_PATH]; /* here: "" is the list of drives */
static int64_t folder_time;       /* when the folder in use last changed */
static int unsure;                /* it changed so recently that another change could carry the same time */
static struct tube_event todo[16];
static int ntodo;
static pthread_mutex_t bmu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t bwake = PTHREAD_COND_INITIALIZER;

void library_event(const struct tube_event *e) {
    pthread_mutex_lock(&bmu);
    if (ntodo && e->kind == TUBE_SCROLL && todo[ntodo - 1].kind == TUBE_SCROLL) todo[ntodo - 1] = *e; /* a dragged slider sends many: only the last counts */
    else if (ntodo < 16) todo[ntodo++] = *e;
    pthread_cond_signal(&bwake);
    pthread_mutex_unlock(&bmu);
}
static void forget_list(void) { for (int i = 0; i < count; i++) { free(list[i].name); free(list[i].path); } count = 0; }
static void add(int is_folder, const char *name, const char *path) {
    if (count >= 5000 || strlen(path) >= TUBE_PATH) return;
    if (count == room_for) {
        void *p = realloc(list, (room_for ? room_for * 2 : 64) * sizeof *list);
        if (!p) return;
        list = p; room_for = room_for ? room_for * 2 : 64;
    }
    struct entry e = {is_folder, 0, strdup(name), strdup(path)};
    if (!e.name || !e.path) { free(e.name); free(e.path); return; }
    list[count++] = e;
}
static int by_name(const void *a, const void *b) { /* Up one folder, then folders, and clip 2 before clip 10 */
    const struct entry *x = a, *y = b;
    if (x->folder != y->folder) return y->folder - x->folder;
    const char *p = x->name, *q = y->name;
    while (*p && *q) {
        if (isdigit((unsigned char)*p) && isdigit((unsigned char)*q)) {
            char *pe, *qe;
            unsigned long long m = strtoull(p, &pe, 10), n = strtoull(q, &qe, 10);
            if (m != n) return m < n ? -1 : 1;
            p = pe; q = qe;
        } else {
            int c = tolower((unsigned char)*p) - tolower((unsigned char)*q);
            if (c) return c;
            p++; q++;
        }
    }
    return *p ? 1 : *q ? -1 : strcmp(x->path, y->path);
}
static int is_video(const char *n) {
    const char *dot = strrchr(n, '.');
    return dot && (!strcasecmp(dot, ".mp4") || !strcasecmp(dot, ".mov") || !strcasecmp(dot, ".m4v"));
}
/* shown on the page: 31 characters at most, cut in the middle, and never in the middle of a character */
static void shorten(const char *s, size_t len, char *o) {
    enum { MOST = 31 };
    char t[TUBE_PATH];
    if (len >= sizeof t) len = sizeof t - 1;
    memcpy(t, s, len); t[len] = 0;
    for (char *c = t; *c; c++) if ((unsigned char)*c < 32) *c = ' ';
    if (len <= MOST) { memcpy(o, t, len + 1); return; }
    size_t a = 16, b = len - 12;
    while (a && (t[a] & 0xC0) == 0x80) a--;
    while (b < len && (t[b] & 0xC0) == 0x80) b++;
    memcpy(o, t, a); memcpy(o + a, "...", 3); memcpy(o + a + 3, t + b, len - b + 1);
}
static void drives(void) {
    if (S.drives) {
        char all[2048], *save = 0;
        snprintf(all, sizeof all, "%s", S.drives);
        for (char *p = strtok_r(all, ":", &save); p; p = strtok_r(0, ":", &save)) add(1, strrchr(p, '/') ? strrchr(p, '/') + 1 : p, p);
        return;
    }
    struct stat st;
    if (!stat("/nvme", &st)) add(1, "Internal drive", "/nvme");
    struct stat top;
    DIR *d = opendir("/media");
    if (!d || stat("/media", &top)) { if (d) closedir(d); return; }
    for (struct dirent *e; (e = readdir(d));) {
        char path[300];
        snprintf(path, sizeof path, "/media/%s", e->d_name);
        if (e->d_name[0] != '.' && !lstat(path, &st) && S_ISDIR(st.st_mode) && st.st_dev != top.st_dev) add(1, e->d_name, path); /* only what's really plugged in */
    }
    closedir(d);
}
static int scan(const char *path, int folders) { /* 0 if it could be read */
    forget_list();
    if (path[0] && folders) add(UP, "Up one folder", "");
    if (!path[0]) { if (folders) drives(); }
    else {
        DIR *d = opendir(path);
        if (!d) return -1;
        for (struct dirent *e; (e = readdir(d));) {
            char full[TUBE_PATH + 260];
            struct stat st;
            if (e->d_name[0] == '.' || e->d_name[0] == '$' || !strcmp(e->d_name, "System Volume Information")) continue; /* a Mac leaves ._ files next to every video */
            snprintf(full, sizeof full, "%s/%s", path, e->d_name);
            int dir = e->d_type == DT_DIR, file = e->d_type == DT_REG;
            if (!dir && !file) { if (stat(full, &st)) continue; dir = S_ISDIR(st.st_mode); file = S_ISREG(st.st_mode); }
            if (dir && folders) add(1, e->d_name, full);
            else if (file && is_video(e->d_name)) add(0, e->d_name, full);
        }
        closedir(d);
    }
    if (count) qsort(list, count, sizeof *list, by_name);
    return 0;
}
static double length_of(const char *path) { /* only the start of the file is read */
    AVFormatContext *f = 0;
    double s = -1;
    if (avformat_open_input(&f, path, 0, 0) < 0) return -1;
    for (unsigned i = 0; i < f->nb_streams; i++) {
        AVStream *st = f->streams[i];
        if (st->codecpar->codec_type != AVMEDIA_TYPE_VIDEO || (st->disposition & AV_DISPOSITION_ATTACHED_PIC) || !avcodec_find_decoder(st->codecpar->codec_id)) continue;
        s = f->duration > 0 ? f->duration / 1e6 : st->duration > 0 ? st->duration * av_q2d(st->time_base) : .01;
    }
    avformat_close_input(&f);
    return s;
}
static int failed; /* the folder can't be read */
static void show_list(void) {
    fetch_folder(failed ? "" : folder); /* where downloads go */
    static struct tube_view v; /* only this thread */
    memset(&v, 0, sizeof v);
    if (first > count - TUBE_ROWS) first = count - TUBE_ROWS;
    if (first < 0) first = 0;
    v.browsing = !browsing ? TUBE_AT_VIDEOS : here[0] ? TUBE_AT_FOLDER : TUBE_AT_DRIVES; v.start = start; v.first = first; v.total = count; v.opened = opened; v.jumped = jumped; v.picked = -1;
    for (int i = 0; i < TUBE_ROWS && first + i < count; i++) {
        const struct entry *e = &list[first + i];
        const char *dot = e->folder ? 0 : strrchr(e->name, '.');
        v.row[i].kind = e->folder == UP ? TUBE_ROW_UP : e->folder ? TUBE_ROW_FOLDER : browsing || e->secs < 0 ? TUBE_ROW_DIM : TUBE_ROW_VIDEO;
        v.row[i].id = browsing || e->folder ? 0 : tube_id(e->path);
        shorten(e->name, dot ? (size_t)(dot - e->name) : strlen(e->name), v.row[i].name);
        int s = (int)(e->secs + .5);
        if (e->secs < 0) snprintf(v.row[i].length, sizeof v.row[i].length, "Can't play");
        else if (e->secs > 0) snprintf(v.row[i].length, sizeof v.row[i].length, "%d:%02d", s / 60, s % 60);
        if (!browsing && pick[0] && !strcmp(pick, e->path)) v.picked = i;
    }
    const char *at = browsing ? here : folder;
    if (browsing && !here[0]) snprintf(v.where, sizeof v.where, "Pick a drive");
    else if (!at[0]) snprintf(v.where, sizeof v.where, "No folder yet");
    else if (failed) snprintf(v.where, sizeof v.where, "Can't find that folder");
    else { const char *n = strrchr(at, '/'); n = n && n[1] ? n + 1 : at; if (!strcmp(at, "/nvme")) n = "Internal drive"; shorten(n, strlen(n), v.where); }
    snprintf(v.folder, sizeof v.folder, "%s", folder);
    snprintf(v.pick, sizeof v.pick, "%s", pick);
    tube_write(&L->view_seq, &L->view, &v, sizeof v);
}
static int64_t changed_at(const char *path) {
    struct stat st;
    if (!path[0] || stat(path, &st)) return 0;
#ifdef __APPLE__
    return st.st_mtimespec.tv_sec * 1000000000ll + st.st_mtimespec.tv_nsec;
#else
    return st.st_mtim.tv_sec * 1000000000ll + st.st_mtim.tv_nsec;
#endif
}
static void open_folder(void) { /* the one in use */
    struct entry *was = list;
    int n = count;
    list = 0; count = room_for = 0;
    folder_time = changed_at(folder); /* before reading it: a change in between then counts as new */
    unsure = folder_time && llabs((long long)time(0) - folder_time / 1000000000ll) < 4;
    failed = folder[0] && scan(folder, 0);
    if (!folder[0] || failed) forget_list();
    for (int i = 0; n && i < count; i++) { /* keep the lengths we already know */
        struct entry *e = bsearch(&list[i], was, n, sizeof *was, by_name);
        if (e && !strcmp(e->path, list[i].path) && e->secs > 0) list[i].secs = e->secs;
    }
    for (int i = 0; i < n; i++) { free(was[i].name); free(was[i].path); }
    free(was);
}
static int is_drive(const char *p) {
    if (S.drives) { size_t n = strlen(p); for (const char *a = S.drives; a; a = strchr(a, ':') ? strchr(a, ':') + 1 : 0) if (!strncmp(a, p, n) && (a[n] == ':' || !a[n])) return 1; return 0; }
    return !strcmp(p, "/nvme") || (!strncmp(p, "/media/", 7) && !strchr(p + 7, '/'));
}
static void go(void) {
    first = 0; opened++; failed = scan(here, 1) != 0;
    start = failed || !here[0] ? 0 : -1; /* nothing but videos in it: the wheel starts on Use this folder */
    for (int i = count; i-- > 0;) if (list[i].folder == 1) start = i;
    if (!count) start = -1;
}
static void go_up(void) {
    if (!browsing || !here[0]) return;
    char from[TUBE_PATH];
    memcpy(from, here, sizeof from);
    if (is_drive(here)) here[0] = 0; else *strrchr(here, '/') = 0;
    go();
    for (int i = 0; i < count; i++) if (list[i].folder == 1 && !strcmp(list[i].path, from)) { start = i; first = i - TUBE_ROWS / 2; } /* back where we came from. show_list() keeps first in range */
}
static void act(const struct tube_event *e) {
    int i = first + (int)e->n;
    switch (e->kind) {
        case TUBE_BROWSE:
            browse(!browsing); first = 0; opened++; pick[0] = 0; failed = 0;
            if (browsing) { snprintf(here, sizeof here, "%s", folder); go(); if (failed) { here[0] = 0; go(); } }
            else { open_folder(); start = count ? 0 : -1; }
            break;
        case TUBE_UP: go_up(); break;
        case TUBE_USE:
            if (!browsing || !here[0]) break;
            snprintf(folder, sizeof folder, "%s", here);
            browse(0); first = 0; opened++;
            open_folder(); start = count ? 0 : -1;
            break;
        case TUBE_ROW:
            if (e->n >= TUBE_ROWS || i >= count) break;
            if (browsing) {
                if (!list[i].folder) break;
                if (list[i].folder == UP) { go_up(); break; }
                snprintf(here, sizeof here, "%s", list[i].path);
                go();
            } else if (list[i].secs >= 0) {
                if (!strcmp(pick, list[i].path)) pick[0] = 0; /* tapped again: done */
                else snprintf(pick, sizeof pick, "%s", list[i].path);
            }
            break;
        case TUBE_SCROLL: first = e->n < 5000 ? (int)e->n : 0; break;
        case TUBE_UNPICK: pick[0] = 0; break;
        case TUBE_SHOW: {
            static struct tube_pad p; /* only this thread */
            if (browsing || e->n >= TUBE_NOTES || !tube_read(&L->pads[e->n].seq, &p, &L->pads[e->n].pad, sizeof p, 0)) break;
            for (int j = 0; j < count; j++) if (!strcmp(list[j].path, p.path) && (j < first || j >= first + TUBE_ROWS)) {
                first = j - TUBE_ROWS / 2 < 0 ? 0 : j - TUBE_ROWS / 2; start = j; jumped++;
                break;
            }
            break;
        }
    }
}
static void *browser(void *x) {
    (void)x;
    uint32_t loaded = 0;
    double looked = now();
    show_list();
    for (;;) {
        struct tube_event e;
        int got = 0, changed = 0;
        pthread_mutex_lock(&bmu);
        if (ntodo) { e = todo[0]; memmove(todo, todo + 1, --ntodo * sizeof *todo); got = 1; }
        pthread_mutex_unlock(&bmu);
        if (got) { act(&e); changed = 1; }
        uint32_t s = tube_get(&L->folder_seq);
        if (s != loaded) { /* a project was opened */
            char f[TUBE_PATH];
            if (tube_read(&L->folder_seq, f, L->folder, sizeof f, &s)) {
                loaded = s; f[TUBE_PATH - 1] = 0;
                if (strcmp(f, folder)) { /* the plugin also echoes the folder we just told it about */
                    memcpy(folder, f, sizeof folder);
                    browse(0); first = 0; opened++; pick[0] = 0;
                    open_folder(); start = count ? 0 : -1;
                    changed = 1;
                }
            }
        }
        if (now() - looked > 2000) { /* files added, or the drive came or went */
            looked = now();
            if (!browsing && folder[0]) {
                int64_t t = changed_at(folder);
                if (t != folder_time || unsure || (failed && t)) { open_folder(); changed = 1; }
            }
        }
        if (changed) { show_list(); continue; }
        /* nothing to do: look up the length of one more of the videos you can see */
        struct entry *want = 0;
        for (int i = first; !browsing && i < count && i < first + TUBE_ROWS && !want; i++) if (!list[i].folder && !list[i].secs) want = &list[i];
        if (want) { want->secs = length_of(want->path); show_list(); continue; }
        struct timespec t;
        clock_gettime(CLOCK_REALTIME, &t);
        t.tv_nsec += 100000000; t.tv_sec += t.tv_nsec / 1000000000; t.tv_nsec %= 1000000000;
        pthread_mutex_lock(&bmu);
        if (!ntodo) pthread_cond_timedwait(&bwake, &bmu, &t);
        pthread_mutex_unlock(&bmu);
    }
    return 0;
}

/* ---------------------------------------------------------------- setting up */
static int make_folder(char *path) { /* mkdir -p, for the last two levels only */
    char *s = strrchr(path, '/');
    if (!s) return -1;
    *s = 0;
    mkdir(path, 0755);
    *s = '/';
    mkdir(path, 0755);
    return access(path, W_OK);
}
static int choose_copies(void) {
    if (S.copies) { snprintf(copies, sizeof copies, "%s", S.copies); return make_folder(copies); }
    struct stat st;
    snprintf(copies, sizeof copies, "/nvme/MPC Tube/Ready");
    if (!stat("/nvme", &st) && !make_folder(copies)) return 0;
    snprintf(copies, sizeof copies, "%s", S.content); /* DRIVE/VST2 Plugins/the plugin/Content/ */
    for (int i = 0; i < 4; i++) { char *s = strrchr(copies, '/'); if (!s) return -1; *s = 0; }
    if (!copies[0] || strlen(copies) > PATHS - 40) return -1;
    strcat(copies, "/MPC Tube/Ready");
    return make_folder(copies);
}
const char *library_home(void) {
    static char h[PATHS];
    snprintf(h, sizeof h, "%s", copies);
    char *s = strrchr(h, '/');
    if (s) *s = 0;
    return h;
}
int library_open(const struct library_setup *s) {
    S = *s; L = s->link;
    opened = (uint32_t)time(0); /* never the number a stage before us used: the plugin compares */
    av_log_set_level(AV_LOG_FATAL);
    if (choose_copies()) { fprintf(stderr, "nowhere to keep ready copies (%s): %s\n", copies, strerror(errno)); copies[0] = 0; }
    DIR *d = opendir(copies);
    for (struct dirent *e; d && (e = readdir(d));) { /* half-made copies from a crash */
        char name[256], path[PATHS + 300];
        size_t n = strlen(e->d_name);
        if (n != 26 || strcmp(e->d_name + 21, ".part")) continue;
        memcpy(name, e->d_name, 21); name[21] = 0;
        snprintf(path, sizeof path, "%s/%s", copies, e->d_name);
        if (is_copy(name)) unlink(path);
    }
    if (d) closedir(d);
    for (int n = 0; n < TUBE_NOTES; n++) tube_set(&L->info[n], TUBE_PAD_NONE);
    demo = reel_for(TUBE_DEMO "neon-night.mp4");
    if (demo) demo->always = demo->wanted = 1;
    card = reel_for(TUBE_DEMO "loading.mp4");
    if (card) card->always = card->wanted = 1;
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 1 << 20);
    return pthread_create(&t, &a, shelf, 0) || pthread_create(&t, &a, copier, 0) || pthread_create(&t, &a, browser, 0) ? -1 : 0;
}

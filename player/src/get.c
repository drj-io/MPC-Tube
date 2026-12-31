/* mpctube-get: puts YouTube videos in the folder MPC Tube is using.
 *
 *   mpctube-get CONTENT/ HOME
 *
 * The stage starts this when Download from YouTube is tapped, and talks to it in lines of text (see fetch.c):
 *   in   Fpath  the folder in use      O  open the phone page      C  close it      P1, P0  videos play, or stopped
 *   out  Ahttp://...  the page is open here. Just A: it's closed
 *        Jstate percent waiting words   what the MPC's page should say. state: GET_...
 *        S  a phone with the right address has been here, so the code on the MPC's screen has done its job
 * When the input closes, the stage is gone, and so are we.
 *
 * It does two things. It serves one small page to phones on the same network, and it runs yt-dlp, which does the real
 * work. HOME is the MPC Tube folder on the drive, where a newer yt-dlp is kept.
 *
 * Plugins have every right on an MPC, and this one listens to the network and runs a big program that reads things from
 * the internet. So:
 *   - The page only answers to its own network, and to addresses with the random code in them.
 *   - Of the text that comes in, only the 11 characters of a YouTube video's id are used. We make the address ourselves.
 *   - yt-dlp and its helper run as the user nobody. They hand us the video through a pipe, and we write the file.
 *   - It runs twice for each video: once for the picture, once for the sound. See sound.h for why, and for where the sound goes.
 *   - What's being downloaded has a hidden name until it's complete.
 * Everything here is one thread and one poll(). At most one download runs, and the others wait. */
#define _GNU_SOURCE
#include "get_page.h"
#include "sound.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <grp.h>
#include <sched.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif

#define LONGEST 900                 /* seconds. A ready copy of 15 minutes is a few GB */
#define SPARE (2ll << 30)           /* never fill a drive. The same as library.c */
#define IDLE_MS (10 * 60e3)         /* the page closes by itself after this long without a new link */
#define STUCK_MS 90e3               /* yt-dlp said nothing for this long */
#define PORT 8088                   /* or one of the next few */
#define PATHS 1200
#define NOBODY 65534
enum { JOBS = 8, CONNS = 12, ASK_MAX = 4096 };

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static char content[PATHS], home[PATHS], folder[512];
static int playing;
static double idle_ms = IDLE_MS, stuck_ms = STUCK_MS; /* tests are less patient */
static void copy_text(char *to, size_t size, const char *from) { /* never cut inside a character */
    size_t n = strlen(from);
    if (n >= size) { n = size - 1; while (n && ((unsigned char)from[n] & 0xC0) == 0x80) n--; }
    memmove(to, from, n);
    to[n] = 0;
}

/* ---------------------------------------------------------------- the downloads */
enum { WAITING = 0, LOOKING = 1, GETTING = 2, DONE = 3, FAILED = 4 }; /* the page and fetch.c know these numbers */
struct job {
    int id, state, update;          /* update: not a video, but a newer yt-dlp */
    char vid[12], folder[512], title[256], say[64], more[200]; /* say: at most 31 characters, for the MPC's page. more: for the phone */
    long long size, got;
    int percent;
};
static struct job jobs[JOBS];       /* in order. The finished ones stay to be seen, until their place is needed */
static int njobs, last_id;
static double rest;                 /* the next one waits until then, so the MPC gets to see how this one ended */
static struct {                     /* the one that's running */
    int id, step;                   /* id: 0 is none. step: for a video: 0 the picture, 1 the sound. For an update: 0 fetching it, 1 asking its version */
    pid_t pid;
    int out, err, file;             /* its two pipes, and the file we write */
    char tmp[64], part[PATHS], apart[PATHS], line[2048], version[32], why[200];   /* apart: the sound, while it comes */
    int nline;
    double heard, resume;           /* resume: read no more before then, to go easy on the drive */
    long long since_sync;
    unsigned char start[16];
} run = {.out = -1, .err = -1, .file = -1};
static struct job *job_of(int id) { for (int i = 0; i < njobs; i++) if (jobs[i].id == id) return &jobs[i]; return 0; }

static char told[320];
static void tell(void) { /* the MPC's page shows one line: the running download, else the last one that ended */
    struct job *show = 0;
    int waiting = 0;
    for (int i = 0; i < njobs; i++) {
        if (jobs[i].state == WAITING) waiting++;
        if (jobs[i].id == run.id) show = &jobs[i];
    }
    for (int i = 0; i < njobs && !run.id; i++) if (jobs[i].state != WAITING) show = &jobs[i];
    char s[320];
    if (!show) snprintf(s, sizeof s, "J0 0 %d ", waiting);
    else snprintf(s, sizeof s, "J%d %d %d %s", show->state, show->percent, waiting, show->say[0] ? show->say : show->title);
    if (!strcmp(s, told)) return;
    copy_text(told, sizeof told, s);
    printf("%s\n", s);
}
static void words(struct job *j, const char *say, const char *more) {
    copy_text(j->say, sizeof j->say, say);
    copy_text(j->more, sizeof j->more, more ? more : "");
}

/* A file name for a title: nothing a drive or a Mac can't have, no more than 100 bytes, never cut inside a character */
static void clean_name(const char *title, const char *vid, char *o, size_t size) {
    size_t n = 0, most = size - 1 < 100 ? size - 1 : 100;
    for (const unsigned char *s = (const unsigned char *)title; *s;) {
        int len = *s < 0x80 ? 1 : *s >= 0xC2 && *s < 0xE0 ? 2 : *s >= 0xE0 && *s < 0xF0 ? 3 : *s >= 0xF0 && *s < 0xF5 ? 4 : 0;
        for (int i = 1; i < len; i++) if ((s[i] & 0xC0) != 0x80) len = 0;
        if (!len) { s++; continue; }
        if (n + (size_t)len > most) break;
        if (len == 1 && (*s < 32 || *s == 127 || strchr("\\/:*?\"<>|", *s))) { if (n && o[n - 1] != ' ') o[n++] = ' '; }
        else if (!(len == 1 && *s == ' ' && (!n || o[n - 1] == ' ')) && !(len == 1 && !n && (*s == '.' || *s == '$'))) { memcpy(o + n, s, (size_t)len); n += (size_t)len; }
        s += len;
    }
    while (n && (o[n - 1] == ' ' || o[n - 1] == '.')) n--;
    o[n] = 0;
    if (!n) snprintf(o, size, "YouTube %s", vid);
}

static void sweep_dir(int at, const char *name) { /* rm -r, without ever following a link */
    int fd = openat(at, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    DIR *d = fd < 0 ? 0 : fdopendir(fd);
    if (!d) { if (fd >= 0) close(fd); return; }
    for (struct dirent *e; (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (unlinkat(fd, e->d_name, 0)) sweep_dir(fd, e->d_name);
    }
    closedir(d);
    unlinkat(at, name, AT_REMOVEDIR);
}
static int copy_file(const char *from, const char *to, int mode) {
    int a = open(from, O_RDONLY | O_NOFOLLOW | O_CLOEXEC), b = -1, bad = 1;
    struct stat st;
    static char buf[1 << 16];
    if (a >= 0 && !fstat(a, &st) && S_ISREG(st.st_mode) && (b = open(to, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0700)) >= 0) {
        ssize_t n;
        bad = 0;
        while ((n = read(a, buf, sizeof buf)) > 0) if (write(b, buf, (size_t)n) != n) { bad = 1; break; }
        if (n < 0 || fsync(b)) bad = 1;
        fchmod(b, (mode_t)mode); /* a drive without rights says no, and that's fine */
    }
    if (a >= 0) close(a);
    if (b >= 0) { close(b); if (bad) unlink(to); }
    return bad ? -1 : 0;
}

/* Which yt-dlp: the one that came with the plugin, or a newer one from the Update button. Versions are dates, so they sort */
static int is_version(const char *s) { return strlen(s) >= 10 && strlen(s) < 24 && strspn(s, "0123456789.") == strlen(s) && s[4] == '.' && s[7] == '.'; }
static void pick_tool(char *path, size_t size, char *version, size_t vsize) {
    char p[PATHS + 32], v[32] = "";
    snprintf(p, sizeof p, "%syt-dlp.version", content);
    FILE *f = fopen(p, "r");
    if (f) { if (fscanf(f, "%31s", v) != 1) v[0] = 0; fclose(f); }
    snprintf(path, size, "%syt-dlp", content);
    DIR *d = opendir(home);
    for (struct dirent *e; d && (e = readdir(d));) {
        if (strncmp(e->d_name, "yt-dlp-", 7) || !is_version(e->d_name + 7) || strcmp(e->d_name + 7, v) <= 0) continue;
        copy_text(v, sizeof v, e->d_name + 7);
        snprintf(path, size, "%s/%s", home, e->d_name);
    }
    if (d) closedir(d);
    copy_text(version, vsize, v);
}

static void let_go(void) { /* the running program and everything it left */
    if (run.pid > 0) { kill(-run.pid, SIGKILL); kill(run.pid, SIGKILL); waitpid(run.pid, 0, 0); }
    if (run.out >= 0) close(run.out);
    if (run.err >= 0) close(run.err);
    if (run.file >= 0) close(run.file);
    if (run.part[0]) unlink(run.part);
    if (run.apart[0]) unlink(run.apart);
    if (run.tmp[0]) sweep_dir(AT_FDCWD, run.tmp);
    memset(&run, 0, sizeof run);
    run.out = run.err = run.file = -1;
}
static void end(int state, const char *say, const char *more) {
    struct job *j = job_of(run.id);
    if (j) words(j, say, more); /* first: they may be in what let_go() clears */
    let_go();
    if (!j) return;
    say = j->say; more = j->more;
    j->state = state;
    if (state == DONE) j->percent = 100;
    rest = now() + 300;
    fprintf(stderr, "get %s: %s%s%s\n", j->update ? "yt-dlp" : j->vid, say[0] ? say : "done", more[0] ? ": " : "", more);
}

static int start(char *const argv[]) { /* as nobody, in the temporary folder, with two pipes back to us */
    int o[2], e[2];
    if (pipe(o)) return -1;
    if (pipe(e)) { close(o[0]); close(o[1]); return -1; }
    pid_t us = getpid(), pid = fork();
    if (!pid) {
        setpgid(0, 0);
        int null = open("/dev/null", O_RDONLY);
        dup2(null, 0); dup2(o[1], 1); dup2(e[1], 2);
        for (int f = 3; f < 256; f++) close(f);
        signal(SIGPIPE, SIG_DFL);
        if (chdir(run.tmp)) _exit(126);
#ifdef __linux__
        if (!geteuid() && (setgroups(0, 0) || setresgid(NOBODY, NOBODY, NOBODY) || setresuid(NOBODY, NOBODY, NOBODY))) _exit(126);
        prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
        prctl(PR_SET_PDEATHSIG, SIGKILL);
#endif
        if (getppid() != us) _exit(126);
        char h[80], t[80];
        snprintf(h, sizeof h, "HOME=%s", run.tmp); snprintf(t, sizeof t, "TMPDIR=%s", run.tmp);
        char *env[] = {h, t, "PATH=/usr/bin:/bin", "LANG=C.UTF-8", 0};
        execve(argv[0], argv, env);
        _exit(127);
    }
    close(o[1]); close(e[1]);
    if (pid < 0) { close(o[0]); close(e[0]); return -1; }
    setpgid(pid, pid);
    run.pid = pid; run.out = o[0]; run.err = e[0]; run.heard = now(); run.nline = 0;
    for (int i = 0; i < 2; i++) { int f = i ? run.err : run.out; fcntl(f, F_SETFL, O_NONBLOCK); fcntl(f, F_SETFD, FD_CLOEXEC); }
    return 0;
}
static int64_t room_in(const char *path) { struct statvfs v; return statvfs(path, &v) ? -1 : (int64_t)v.f_bavail * (int64_t)v.f_frsize; }

static char tool[PATHS + 64], helper[128], url[64];   /* set up by begin(), used by both passes */

/* One pass: the picture, then the sound. Two files, because YouTube no longer serves both in one above 360 lines (sound.h). */
static int start_fetch(int sound) {
    char *argv[] = {tool, "--ignore-config", "--no-playlist", "--no-cache-dir", "--no-js-runtimes", "--js-runtimes", helper, "--socket-timeout", "20", "--no-progress",
                    "-f", sound ? "ba[ext=m4a][protocol=https]/ba[acodec^=mp4a][protocol=https]"
                                : "bv[vcodec^=avc1][ext=mp4][protocol=https]/b[vcodec^=avc1][ext=mp4][protocol=https]",
                    "-S", sound ? "abr" : "res:1080,fps:30",
                    "--print", "before_dl:TUBE %(duration)s %(filesize,filesize_approx)s %(live_status)s %(title)s", "--no-simulate", "-o", "-", url, 0};
    return start(argv);
}

static void begin(struct job *j) {
    static char mine[PATHS + 64], js[PATHS + 64], in[96];
    memset(&run, 0, sizeof run);
    run.out = run.err = run.file = -1;
    run.id = j->id;
    j->state = LOOKING;
    snprintf(run.tmp, sizeof run.tmp, "/tmp/mpctube-get.XXXXXX");
    if (!mkdtemp(run.tmp)) { run.tmp[0] = 0; end(FAILED, "Couldn't start yt-dlp", strerror(errno)); return; }
    if (!geteuid() && chown(run.tmp, NOBODY, NOBODY)) { end(FAILED, "Couldn't start yt-dlp", strerror(errno)); return; }
    pick_tool(tool, sizeof tool, run.version, sizeof run.version);
    snprintf(mine, sizeof mine, "%s/yt-dlp", run.tmp);
    int bad = 0;
    if (j->update || access(tool, X_OK)) { /* an update replaces its own file. And some drives don't allow running programs */
        bad = copy_file(tool, mine, 0755);
        if (!bad && !geteuid()) bad = chown(mine, NOBODY, NOBODY);
        copy_text(tool, sizeof tool, mine);
    }
    if (j->update) {
        char *argv[] = {tool, "--ignore-config", "-U", 0};
        if (bad || start(argv)) end(FAILED, "Couldn't start yt-dlp", strerror(errno));
        return;
    }
    snprintf(js, sizeof js, "%sqjs", content);
    snprintf(in, sizeof in, "%s/qjs", run.tmp);
    snprintf(helper, sizeof helper, "quickjs:%s", in);
    bad |= copy_file(js, in, 0755);
    snprintf(url, sizeof url, "https://www.youtube.com/watch?v=%s", j->vid);
    /* The picture first: H.264, 1080 lines at most, 30 a second if there's a choice. The sound follows in a second pass. */
    if (bad || start_fetch(0)) end(FAILED, "Couldn't start yt-dlp", strerror(errno));
}

static int has(const char *in, const char *what) { return strcasestr(in, what) != 0; }
static const char *reason(const char *w) { /* yt-dlp's error in at most 31 characters */
    if (has(w, "resolve") || has(w, "timed out") || has(w, "unreachable") || has(w, "Connection") || has(w, "Network")) return "No internet connection";
    if (has(w, "sign in") || has(w, "login") || has(w, "your age") || has(w, "age-restricted")) return "YouTube wants a sign-in for it";
    if (has(w, "live event") || has(w, "Premieres")) return "It hasn't started yet";
    if (has(w, "unavailable") || has(w, "private") || has(w, "removed") || has(w, "not available in your")) return "That video isn't available";
    if (has(w, "Requested format")) return "No version of it we can play";
    if (has(w, "No space")) return "The MPC is short of memory";
    return "Didn't work. Update yt-dlp?";
}

static void heard(char *s) { /* one line yt-dlp said */
    struct job *j = job_of(run.id);
    if (!strncmp(s, "ERROR", 5)) { copy_text(run.why, sizeof run.why, s); return; }
    if (!j || j->update || run.file >= 0 || strncmp(s, "TUBE ", 5)) return;
    char *w[4] = {0}, *p = s + 5;
    for (int i = 0; i < 3; i++) { w[i] = p; p = strchr(p, ' '); if (!p) return; *p++ = 0; }
    w[3] = p;
    copy_text(j->title, sizeof j->title, w[3]);
    double secs = atof(w[0]);
    long long size = atoll(w[1]);
    if (!strcmp(w[2], "is_live") || !strcmp(w[2], "is_upcoming") || !strcmp(w[2], "post_live")) { end(FAILED, "Can't save a live stream", 0); return; }
    if (secs > LONGEST) { end(FAILED, "Too long (15 minutes at most)", 0); return; }
    int64_t room = room_in(j->folder);
    if (room < 0) { end(FAILED, "Can't find that folder now", 0); return; }
    if (room < SPARE + size) { end(FAILED, "Not enough room on the drive", 0); return; }
    snprintf(run.part, sizeof run.part, "%s/.mpctube-%s.part", j->folder, j->vid);
    DIR *d = opendir(j->folder); /* half a video from a crash. Only one download runs at a time */
    for (struct dirent *e; d && (e = readdir(d));) {
        const size_t len = strlen(e->d_name);   /* ".mpctube-<id>.part" and ".mpctube-<id>.m4a.part" */
        if (!strncmp(e->d_name, ".mpctube-", 9) && len > 5 && !strcmp(e->d_name + len - 5, ".part")) unlinkat(dirfd(d), e->d_name, 0);
    }
    if (d) closedir(d);
    run.file = open(run.part, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (run.file < 0) { run.part[0] = 0; end(FAILED, "Can't write to that folder", strerror(errno)); return; }
    j->size = size; j->state = GETTING;
}

static int whole_mp4(const char *path) { /* its boxes add up to the file, with a table of contents and pictures in it */
    int fd = open(path, O_RDONLY | O_CLOEXEC), moov = 0, mdat = 0;
    struct stat st;
    if (fd < 0) return 0;
    int64_t at = 0, size = fstat(fd, &st) ? 0 : (int64_t)st.st_size;
    for (int guard = 0; at < size && guard < 100000; guard++) {
        unsigned char b[16];
        if (pread(fd, b, 16, at) < 8) break;
        uint64_t n = (uint64_t)b[0] << 24 | (uint64_t)b[1] << 16 | (uint64_t)b[2] << 8 | b[3];
        if (!memcmp(b + 4, "moov", 4)) moov = 1;
        if (!memcmp(b + 4, "mdat", 4)) mdat = 1;
        if (n == 1) { n = 0; for (int i = 8; i < 16; i++) n = n << 8 | b[i]; }
        else if (!n) n = (uint64_t)(size - at);
        if (n < 8 || n > (uint64_t)(size - at)) break;
        at += (int64_t)n;
    }
    close(fd);
    return size && at == size && moov && mdat;
}
static int close_part(void) { /* 0 if what we wrote is safely on the drive */
    int bad = run.file < 0 || fsync(run.file);
    if (run.file >= 0 && close(run.file)) bad = 1;
    run.file = -1;
    return bad;
}
static void saved(struct job *j) {
    char name[160], path[PATHS];
    clean_name(j->title, j->vid, name, sizeof name);
    snprintf(path, sizeof path, "%s/%s.mp4", j->folder, name);
    struct stat st;
    for (int i = 2; !lstat(path, &st) && i < 1000; i++) snprintf(path, sizeof path, "%s/%s %d.mp4", j->folder, name, i);
    if (!lstat(path, &st) || rename(run.part, path)) { end(FAILED, "Can't write to that folder", strerror(errno)); return; }
    run.part[0] = 0;
    int sound = 0;
    if (run.apart[0]) {   /* beside it, hidden, where ready_make() looks. Nothing lists it: see sound.h */
        char beside[PATHS];
        sound = !sound_beside(path, beside, sizeof beside) && !rename(run.apart, beside);
        if (!sound) unlink(run.apart);
        run.apart[0] = 0;
    }
    fprintf(stderr, "get %s: saved %lld MB as %s%s\n", j->vid, j->got >> 20, path, sound ? " (with sound)" : " (no sound)");
    end(DONE, "", 0);
}
static void keep_update(struct job *j, const char *version) {
    char was[32], from[96], to[PATHS + 48], part[PATHS + 56], say[64];
    copy_text(was, sizeof was, run.version);
    if (!is_version(version)) { end(FAILED, "The update didn't work", "The new yt-dlp doesn't run"); return; }
    if (strcmp(version, was) <= 0) { snprintf(say, sizeof say, "yt-dlp %s is the newest", was); end(DONE, say, 0); return; }
    snprintf(from, sizeof from, "%s/yt-dlp", run.tmp);
    snprintf(to, sizeof to, "%s/yt-dlp-%s", home, version);
    snprintf(part, sizeof part, "%s/yt-dlp.part", home);
    unlink(part);
    if (copy_file(from, part, 0755) || rename(part, to)) { unlink(part); end(FAILED, "The update didn't work", strerror(errno)); return; }
    DIR *d = opendir(home); /* the ones it replaces. Only files with our kind of name */
    for (struct dirent *e; d && (e = readdir(d));) if (!strncmp(e->d_name, "yt-dlp-", 7) && is_version(e->d_name + 7) && strcmp(e->d_name + 7, version) < 0) unlinkat(dirfd(d), e->d_name, 0);
    if (d) closedir(d);
    (void)j;
    snprintf(say, sizeof say, "yt-dlp is now %s", version);
    end(DONE, say, 0);
}
/* The picture is safe on the drive. Now the sound, into a file of its own. Anything that goes wrong here leaves the
 * video exactly as it would have been before: saved, and silent. */
static void get_sound(struct job *j) {
    snprintf(run.apart, sizeof run.apart, "%s/.mpctube-%s.m4a.part", j->folder, j->vid);
    unlink(run.apart);
    run.file = open(run.apart, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (run.file < 0) { run.apart[0] = 0; saved(j); return; }
    close(run.out); close(run.err); run.out = run.err = -1;
    run.step = 1; run.why[0] = 0; run.since_sync = 0;
    if (start_fetch(1)) { close_part(); unlink(run.apart); run.apart[0] = 0; saved(j); }
}

static void finished(void) { /* both pipes are closed */
    struct job *j = job_of(run.id);
    int st = 0;
    if (waitpid(run.pid, &st, 0) != run.pid) st = -1;
    kill(-run.pid, SIGKILL); /* anything it left running */
    run.pid = 0;
    int ok = WIFEXITED(st) && !WEXITSTATUS(st);
    if (!j) { let_go(); return; }
    if (j->update && run.step) { char v[32]; copy_text(v, sizeof v, run.why); v[strcspn(v, "\r\n ")] = 0; keep_update(j, ok ? v : ""); return; }
    if (j->update) {
        if (!ok) { end(FAILED, has(run.why, "resolve") || has(run.why, "timed out") ? "No internet connection" : "The update didn't work", run.why); return; }
        close(run.out); close(run.err); run.out = run.err = -1;
        char tool[96];
        snprintf(tool, sizeof tool, "%s/yt-dlp", run.tmp);
        char *argv[] = {tool, "--ignore-config", "--version", 0};
        run.step = 1; run.why[0] = 0;
        if (start(argv)) end(FAILED, "The update didn't work", strerror(errno));
        return;
    }
    if (run.step) {   /* the sound. It is a bonus: without it the video is kept anyway and simply plays silent */
        if (!ok || close_part()) { if (run.apart[0]) unlink(run.apart); run.apart[0] = 0; }
        saved(j);
        return;
    }
    if (!ok || run.file < 0) { char why[200]; copy_text(why, sizeof why, run.why); end(FAILED, reason(why), why); return; }
    if (j->size > 0 && j->got < j->size / 2) { end(FAILED, "The download broke off", 0); return; }
    if (close_part()) { end(FAILED, "Can't write to that folder", strerror(errno)); return; }
    if (!whole_mp4(run.part)) { end(FAILED, "Didn't work. Update yt-dlp?", "What came in isn't a complete video"); return; }
    get_sound(j);
}

static void take_video(void) { /* the pipe has some of it */
    static char buf[1 << 16];
    struct job *j = job_of(run.id);
    ssize_t n = read(run.out, buf, sizeof buf);
    if (n < 0) return;
    if (!n) { close(run.out); run.out = -1; return; }
    run.heard = now();
    if (!j) return;
    if (j->update) { if (run.step && !run.why[0] && n < (ssize_t)sizeof run.why) { memcpy(run.why, buf, (size_t)n); run.why[n] = 0; } return; } /* its version */
    for (ssize_t done = 0; done < n;) {
        ssize_t w = write(run.file, buf + done, (size_t)(n - done));
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { end(FAILED, errno == ENOSPC ? "Not enough room on the drive" : "Can't write to that folder", strerror(errno)); return; }
        done += w;
    }
    j->got += n;
    if (j->size > 0) j->percent = (int)(j->got * 95 / j->size > 99 ? 99 : j->got * 95 / j->size);   /* the sound comes after, and pushes it the rest of the way */
    /* The drive may be playing samples for a song. So write in small bites instead of one big one now and then, and slow down while videos play */
    if ((run.since_sync += n) >= 1 << 20) {
        run.since_sync = 0;
        if (fsync(run.file)) { end(FAILED, "Can't write to that folder", strerror(errno)); return; }
        if (room_in(j->folder) < SPARE / 2) { end(FAILED, "Not enough room on the drive", 0); return; }
        run.resume = now() + (playing ? 1000 : 50);
    }
}
static void take_words(void) {
    ssize_t n = read(run.err, run.line + run.nline, sizeof run.line - 1 - (size_t)run.nline);
    if (n < 0) return;
    if (!n) { close(run.err); run.err = -1; return; }
    run.heard = now(); run.nline += (int)n; run.line[run.nline] = 0;
    char *s = run.line, *e;
    int id = run.id;
    static char line[2048];
    while ((e = strpbrk(s, "\r\n"))) {
        *e = 0;
        copy_text(line, sizeof line, s);
        heard(line);
        if (run.id != id) return; /* it ended there */
        s = e + 1;
    }
    run.nline -= (int)(s - run.line);
    memmove(run.line, s, (size_t)run.nline + 1);
    if (run.nline >= (int)sizeof run.line - 1) run.nline = 0; /* no line is that long */
}

/* ---------------------------------------------------------------- the phone page */
static struct conn { int fd; double since; char in[ASK_MAX + 1]; int nin; char *out; size_t nout, sent; } conns[CONNS];
static int door = -1, wanted, told_scan;   /* door: listening, only while wanted. wanted: the page is open.
                                           * told_scan: a phone has been here since the page opened, said once */
static double used;
static char code[12], address[64];

static int find_id(const char *s, char *vid) { /* the video in a pasted text, or 0 */
    static const char *const hosts[] = {"youtube.com/", "youtu.be/", "youtube-nocookie.com/"};
    static const char *const ways[] = {"shorts/", "embed/", "live/", "v/"};
    for (int h = 0; h < 3; h++)
        for (const char *p = s; (p = strcasestr(p, hosts[h])); p++) {
            const char *id = 0, *q = p + strlen(hosts[h]);
            if (p > s && p[-1] != '/' && p[-1] != '.' && !isspace((unsigned char)p[-1])) continue; /* notyoutube.com */
            size_t len = strcspn(q, " \t\r\n\"<>");
            if (h == 1) id = q;
            for (int i = 0; i < 4 && !id; i++) if (!strncmp(q, ways[i], strlen(ways[i]))) id = q + strlen(ways[i]);
            if (!id) for (const char *v = q; (v = strstr(v, "v=")) && v < q + len; v++) if (v[-1] == '?' || v[-1] == '&') { id = v + 2; break; }
            if (!id) continue;
            size_t n = 0;
            while (isalnum((unsigned char)id[n]) || id[n] == '-' || id[n] == '_') n++;
            if (n != 11) continue;
            memcpy(vid, id, 11); vid[11] = 0;
            return 1;
        }
    return 0;
}
static struct job *add_job(void) { /* a free place, or the oldest one that's over */
    if (njobs == JOBS) {
        int i = 0;
        while (i < njobs && jobs[i].state != DONE && jobs[i].state != FAILED) i++;
        if (i == njobs) return 0;
        memmove(&jobs[i], &jobs[i + 1], (size_t)(--njobs - i) * sizeof *jobs);
    }
    struct job *j = &jobs[njobs++];
    memset(j, 0, sizeof *j);
    j->id = ++last_id;
    return j;
}
static const char *ask_video(const char *text) { /* 0, or what's wrong */
    char vid[12];
    if (!find_id(text, vid)) return "That's not a link to a YouTube video.";
    if (!folder[0]) return "Pick a folder on the MPC first.";
    for (int i = 0; i < njobs; i++) if (!jobs[i].update && jobs[i].state < DONE && !strcmp(jobs[i].vid, vid) && !strcmp(jobs[i].folder, folder)) return "That one is on its way already.";
    struct job *j = add_job();
    if (!j) return "Eight are waiting already. Try again in a while.";
    copy_text(j->vid, sizeof j->vid, vid);
    copy_text(j->folder, sizeof j->folder, folder);
    snprintf(j->title, sizeof j->title, "youtu.be/%s", vid);
    return 0;
}
static const char *ask_update(void) {
    for (int i = 0; i < njobs; i++) if (jobs[i].update && jobs[i].state < DONE) return "It's updating already.";
    struct job *j = add_job();
    if (!j) return "Eight are waiting already. Try again in a while.";
    j->update = 1;
    copy_text(j->title, sizeof j->title, "Updating yt-dlp");
    return 0;
}
static void ask_stop(int id) {
    struct job *j = job_of(id);
    if (!j || j->state >= DONE) return;
    if (run.id == id) end(FAILED, "Stopped", 0);
    else { j->state = FAILED; words(j, "Stopped", 0); }
}

static void put(char *o, size_t size, size_t *n, const char *f, ...) {
    va_list a;
    va_start(a, f);
    int w = *n < size ? vsnprintf(o + *n, size - *n, f, a) : 0;
    va_end(a);
    if (w > 0) *n += (size_t)w;
    if (*n >= size) *n = size - 1;
}
static void put_text(char *o, size_t size, size_t *n, const char *s) { /* as JSON */
    put(o, size, n, "\"");
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 32 || c == '"' || c == '\\' || c == '<' || c == 127) put(o, size, n, "\\u%04x", c);
        else put(o, size, n, "%c", c);
    }
    put(o, size, n, "\"");
}
static void reply(struct conn *c, int status, const char *type, const char *body, size_t len) {
    const char *name = status == 200 ? "OK" : status == 400 ? "Bad Request" : status == 404 ? "Not Found" : status == 413 ? "Too Large" : "No";
    c->out = malloc(len + 600);
    if (!c->out) { c->nout = c->sent = 0; return; }
    int n = snprintf(c->out, 600, "HTTP/1.1 %d %s\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\n"
        "Referrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n"
        "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; base-uri 'none'; form-action 'none'\r\n\r\n", status, name, type, len);
    memcpy(c->out + n, body, len);
    c->nout = (size_t)n + len; c->sent = 0;
}
static void say(struct conn *c, int status, const char *s) { reply(c, status, "text/plain", s, strlen(s)); }
static void answer(struct conn *c, const char *body) {
    char way[8], path[128];
    if (sscanf(c->in, "%7s %127s HTTP/1.", way, path) != 2) { say(c, 400, "?"); return; }
    size_t n = strlen(code);
    int get = !strcmp(way, "GET"), post = !strcmp(way, "POST");
    if (!n || path[0] != '/' || strncmp(path + 1, code, n) || (path[n + 1] && path[n + 1] != '/')) { say(c, 404, "Scan the code on the MPC again."); return; }
    if (!told_scan) { told_scan = 1; printf("S\n"); }   /* the right address, so a phone is here and the code has done its job */
    const char *what = path + 1 + n;
    if (get && (!*what || !strcmp(what, "/"))) { reply(c, 200, "text/html", (const char *)get_page, get_page_len); return; }
    if (get && !strcmp(what, "/state")) {
        static char o[16384];
        size_t at = 0;
        char tool[PATHS + 64], v[32];
        const char *f = strrchr(folder, '/');
        pick_tool(tool, sizeof tool, v, sizeof v);
        put(o, sizeof o, &at, "{\"folder\":"); put_text(o, sizeof o, &at, f && f[1] ? f + 1 : folder);
        put(o, sizeof o, &at, ",\"version\":"); put_text(o, sizeof o, &at, v);
        put(o, sizeof o, &at, ",\"jobs\":[");
        for (int i = njobs; i-- > 0;) {
            struct job *j = &jobs[i];
            put(o, sizeof o, &at, "{\"id\":%d,\"state\":%d,\"percent\":%d,\"title\":", j->id, j->state, j->percent); put_text(o, sizeof o, &at, j->title);
            put(o, sizeof o, &at, ",\"say\":"); put_text(o, sizeof o, &at, j->say);
            put(o, sizeof o, &at, ",\"more\":"); put_text(o, sizeof o, &at, j->more);
            put(o, sizeof o, &at, "}%s", i ? "," : "");
        }
        put(o, sizeof o, &at, "]}");
        reply(c, 200, "application/json", o, at);
        return;
    }
    if (!post) { say(c, 404, "Nothing here."); return; }
    const char *wrong = "Nothing here.";
    if (!strcmp(what, "/get")) wrong = ask_video(body);
    else if (!strcmp(what, "/update")) wrong = ask_update();
    else if (!strcmp(what, "/stop")) { ask_stop(atoi(body)); wrong = 0; }
    used = now();
    say(c, wrong ? 400 : 200, wrong ? wrong : "OK");
}
static void hang_up(struct conn *c) { close(c->fd); free(c->out); memset(c, 0, sizeof *c); c->fd = -1; }
static void read_ask(struct conn *c) {
    ssize_t n = read(c->fd, c->in + c->nin, (size_t)(ASK_MAX - c->nin));
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
    if (n <= 0) { hang_up(c); return; }
    c->nin += (int)n; c->in[c->nin] = 0;
    if (strlen(c->in) != (size_t)c->nin) { say(c, 400, "?"); return; } /* a zero byte: nothing we know sends that */
    char *body = strstr(c->in, "\r\n\r\n");
    if (!body) { if (c->nin == ASK_MAX) say(c, 413, "Too long."); return; }
    long len = 0;
    char *l = strcasestr(c->in, "\r\nContent-Length:");
    if (l && l < body) len = strtol(l + 17, 0, 10);
    body += 4;
    if (len < 0 || len > ASK_MAX - (body - c->in)) { say(c, 413, "Too long."); return; }
    if (c->nin - (body - c->in) < len) return; /* the rest is on its way */
    body[len] = 0;
    answer(c, body);
}
static int is_near(const struct sockaddr_in *a) { /* only private networks */
    uint32_t ip = ntohl(a->sin_addr.s_addr);
    return ip >> 24 == 10 || ip >> 24 == 127 || ip >> 20 == 0xAC1 || ip >> 16 == 0xC0A8 || ip >> 16 == 0xA9FE;
}
static void visitor(void) {
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    int fd = accept(door, (struct sockaddr *)&a, &n);
    if (fd < 0) return;
    fcntl(fd, F_SETFD, FD_CLOEXEC); fcntl(fd, F_SETFL, O_NONBLOCK);
    struct conn *c = 0;
    for (int i = 0; i < CONNS && !c; i++) if (conns[i].fd < 0) c = &conns[i];
    if (!c) { c = &conns[0]; for (int i = 1; i < CONNS; i++) if (conns[i].since < c->since) c = &conns[i]; hang_up(c); }
    if (a.sin_family != AF_INET || !is_near(&a)) { close(fd); return; }
    c->fd = fd; c->since = now(); c->nin = 0;
}
static int our_address(char *o, size_t size) { /* the one a phone can reach. Wi-Fi or a network cable, whichever is there */
    struct ifaddrs *all = 0;
    int best = 0;
    if (getifaddrs(&all)) return -1;
    for (struct ifaddrs *i = all; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_RUNNING) || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK)) continue;
        const struct sockaddr_in *a = (const struct sockaddr_in *)(const void *)i->ifa_addr;
        int good = !is_near(a) ? 0 : ntohl(a->sin_addr.s_addr) >> 16 == 0xA9FE ? 1 : !strncmp(i->ifa_name, "wl", 2) || !strncmp(i->ifa_name, "e", 1) ? 3 : 2;
        if (good > best && inet_ntop(AF_INET, &a->sin_addr, o, (socklen_t)size)) best = good;
    }
    freeifaddrs(all);
    return best ? 0 : -1;
}
static void shut(void) {
    if (door >= 0) close(door);
    door = -1; code[0] = 0;
    for (int i = 0; i < CONNS; i++) if (conns[i].fd >= 0) hang_up(&conns[i]);
}
static void open_page(void) {
    wanted = 1; used = now(); told_scan = 0;
    if (door < 0) {
        char ip[32];
        unsigned char r[8];
        int f = open("/dev/urandom", O_RDONLY | O_CLOEXEC), yes = 1;
        ssize_t got = f < 0 ? -1 : read(f, r, sizeof r);
        if (f >= 0) close(f);
        if (got != sizeof r || (our_address(ip, sizeof ip) && !(getenv("MPCTUBE_DRY") && strcpy(ip, "127.0.0.1")))) { wanted = 0; printf("J%d 0 0 Connect the MPC to Wi-Fi first\nA\n", FAILED); copy_text(told, sizeof told, "J0 0 0 "); return; }
        for (int i = 0; i < 8; i++) code[i] = "abcdefghjkmnpqrstuvwxyz23456789x"[r[i] & 31]; /* nothing that looks like something else */
        code[8] = 0;
        int port = PORT;
        for (; port < PORT + 10; port++) {
            struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
            door = socket(AF_INET, SOCK_STREAM, 0);
            fcntl(door, F_SETFD, FD_CLOEXEC); fcntl(door, F_SETFL, O_NONBLOCK);
            setsockopt(door, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
            if (!bind(door, (struct sockaddr *)&a, sizeof a) && !listen(door, 8)) break;
            close(door); door = -1;
        }
        if (door < 0) { wanted = 0; code[0] = 0; printf("J%d 0 0 Can't open the phone page\nA\n", FAILED); copy_text(told, sizeof told, "J0 0 0 "); return; }
        snprintf(address, sizeof address, "http://%s:%d/%s", ip, port, code);
    }
    printf("A%s\n", address);
}
static void close_page(void) { if (wanted) printf("A\n"); wanted = 0; shut(); }   /* stop listening at once. A download on its way is through a pipe, and doesn't need the socket */

/* ---------------------------------------------------------------- the stage */
static void order(char *s) {
    if (s[0] == 'F') copy_text(folder, sizeof folder, s + 1);
    else if (s[0] == 'O') open_page();
    else if (s[0] == 'C') close_page();
    else if (s[0] == 'P') playing = s[1] == '1';
}
static int orders(void) { /* 0 when the stage is gone */
    static char in[2048];
    static int n;
    ssize_t r = read(0, in + n, sizeof in - 1 - (size_t)n);
    if (r < 0 && (errno == EINTR || errno == EAGAIN)) return 1;
    if (r <= 0) return 0;
    n += (int)r; in[n] = 0;
    char *s = in, *e;
    while ((e = strchr(s, '\n'))) { *e = 0; order(s); s = e + 1; }
    n -= (int)(s - in);
    memmove(in, s, (size_t)n + 1);
    if (n >= (int)sizeof in - 1) n = 0;
    return 1;
}
static void leftovers(void) { /* of a crash: our temporary folders. The lock on the stage means nobody else uses them */
    DIR *d = opendir("/tmp");
    if (!d || getenv("MPCTUBE_DRY")) { if (d) closedir(d); return; }
    for (struct dirent *e; (e = readdir(d));) if (!strncmp(e->d_name, "mpctube-get.", 12) && strlen(e->d_name) == 18) sweep_dir(dirfd(d), e->d_name);
    closedir(d);
}

int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "The MPC Tube plugin starts this program. See get.c\n"); return 2; }
    copy_text(content, sizeof content, argv[1]);
    copy_text(home, sizeof home, argv[2]);
#ifdef __linux__
    syscall(SYS_close_range, 3, ~0u, 0);
    setpriority(PRIO_PROCESS, 0, 19);
    syscall(SYS_ioprio_set, 1, 0, 3 << 13); /* the drive is for everyone else first */
#endif
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, 0, _IOLBF, 0);
    setvbuf(stderr, 0, _IOLBF, 0);
    for (int i = 0; i < CONNS; i++) conns[i].fd = -1;
    leftovers();
    if (getenv("MPCTUBE_DRY")) { if (getenv("MPCTUBE_IDLE")) idle_ms = atof(getenv("MPCTUBE_IDLE")); if (getenv("MPCTUBE_STUCK")) stuck_ms = atof(getenv("MPCTUBE_STUCK")); }
    used = now();
    for (;;) {
        struct pollfd p[4 + CONNS];
        double t = now();
        int read_out = run.out >= 0 && t >= run.resume && (run.file >= 0 || (job_of(run.id) && job_of(run.id)->update) || run.err < 0);
        p[0] = (struct pollfd){0, POLLIN, 0};
        p[1] = (struct pollfd){door, POLLIN, 0};
        p[2] = (struct pollfd){run.err, POLLIN, 0};
        p[3] = (struct pollfd){read_out ? run.out : -1, POLLIN, 0};
        for (int i = 0; i < CONNS; i++) p[4 + i] = (struct pollfd){conns[i].fd, conns[i].out ? POLLOUT : POLLIN, 0};
        int wait = run.out >= 0 && t < run.resume ? (int)(run.resume - t) + 1 : rest > t ? (int)(rest - t) + 1 : 500;
        if (poll(p, 4 + CONNS, wait) < 0 && errno != EINTR) break;
        if (p[0].revents && !orders()) break;
        if (door >= 0 && p[1].revents) visitor();
        for (int i = 0; i < CONNS; i++) {
            struct conn *c = &conns[i];
            if (c->fd < 0 || c->fd != p[4 + i].fd) continue;
            if (p[4 + i].revents && !c->out) read_ask(c);
            else if (p[4 + i].revents) {
                ssize_t n = write(c->fd, c->out + c->sent, c->nout - c->sent);
                if (n > 0) c->sent += (size_t)n;
                if (c->sent == c->nout || (n < 0 && errno != EAGAIN && errno != EINTR)) { shutdown(c->fd, SHUT_WR); hang_up(c); }
            }
            if (c->fd >= 0 && now() - c->since > 15e3) hang_up(c);
        }
        if (run.id) {
            int id = run.id;
            if (run.err >= 0 && run.err == p[2].fd && p[2].revents) take_words();
            if (run.id == id && run.out >= 0 && run.out == p[3].fd && p[3].revents) take_video();
            if (run.id == id && run.out < 0 && run.err < 0) finished();
            else if (run.id == id && now() - run.heard > stuck_ms) end(FAILED, "YouTube stopped answering", 0);
        }
        if (!run.id && now() >= rest) for (int i = 0; i < njobs; i++) if (jobs[i].state == WAITING) { begin(&jobs[i]); break; }
        tell();
        int busy = run.id != 0;
        for (int i = 0; i < njobs; i++) busy |= jobs[i].state == WAITING;
        if (busy) used = now();
        if (wanted && now() - used > idle_ms) close_page();
        if (!wanted && !busy) { shut(); break; }
    }
    let_go();
    shut();
    return 0;
}

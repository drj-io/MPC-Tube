// Starts the stage (the video program in Content/), keeps it alive, and passes notes to it.
//
// Three rules shape this file:
//   - The audio thread only touches shared memory: no system calls that wait, no locks, no allocation.
//   - The stage must never outlive us. It holds one end of a pipe, and leaves when the other end closes, so it goes even
//     if the MPC app crashes.
//   - Never fork() the MPC app. posix_spawn only, with a clean environment (no LD_PRELOAD).
#pragma once
#include "mpc_plugin.h"
#include "mpc_resources.h"
#include "tube_link.h"

#include <atomic>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <spawn.h>
#include <string>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__)
  #include <sys/syscall.h>
#endif

class StageLink
{
public:
    enum Status { Waiting, Loading, Ready, Elsewhere, Needs64, NoFile, NoScreen, ScreenTrouble, NoMemory, Crashing };

    ~StageLink() { stop(); }

    // UI thread. Safe to call again.
    void start()
    {
        if (running_) return;
#if defined(__arm__)
        status_.store(Needs64);
#else
        if (!openShared()) { status_.store(NoFile); return; }
        quit_ = false;
        pthread_attr_t a;
        pthread_attr_init(&a);
        pthread_attr_setstacksize(&a, 256 * 1024);   // the MPC app locks its memory, so keep it small
        running_ = pthread_create(&thread_, &a, &StageLink::entry, this) == 0;
        pthread_attr_destroy(&a);
#endif
    }

    // UI thread. The screen is the MPC's again when this returns.
    void stop()
    {
        if (running_)
        {
            pthread_mutex_lock(&mutex_);
            quit_ = true;
            pthread_cond_signal(&wake_);
            pthread_mutex_unlock(&mutex_);
            pthread_join(thread_, nullptr);
            running_ = false;
        }
        if (link_ != nullptr) munmap(link_, sizeof(tube_link));
        if (shared_ >= 0) ::close(shared_);
        link_ = nullptr;
        shared_ = -1;
    }

    // ----- audio thread ------------------------------------------------------------------
    void playing() { processing_.store(true, std::memory_order_relaxed); }   // don't start before the MPC really uses us
    void settings(uint32_t video, int after, int spot)
    {
        if (link_ == nullptr) return;
        tube_set(&link_->video, video);
        tube_set(&link_->after, (uint32_t)after);
        tube_set(&link_->spot, (uint32_t)spot);   // which corner the preview plays in
    }
    void hit(int note, bool orStop) { send(orStop ? TUBE_HIT_OR_STOP : TUBE_HIT, note); }
    void off(int note) { send(TUBE_OFF, note); }
    void loading(int note) { send(TUBE_HIT_LOADING, note); }   // it can't play yet: show how far it is
    void clear(int why = 0) { send(TUBE_CLEAR, why); }
    void tap(uint32_t what, int n = 0) { send(what, n); }
    // The stage may start later, or start again after a crash: pads and folder wait for it in the shared memory.
    void pad(int note, const tube_pad& p)
    {
        if (link_ == nullptr) return;
        tube_write(&link_->pads[note].seq, &link_->pads[note].pad, &p, sizeof p);
        tube_set(&link_->pads_rev, link_->pads_rev + 1);
    }
    void folder(const char (&path)[TUBE_PATH]) { if (link_ != nullptr) tube_write(&link_->folder_seq, link_->folder, path, sizeof path); }
    bool listening() const { return link_ != nullptr && tube_get(&link_->listen) != 0; }
    // the sound probe, on while /tmp/mpc-tube-probe is there
    bool probing() const { return link_ != nullptr && tube_get(&link_->probe) != 0; }
    uint32_t soundSeq() const { return link_ != nullptr ? tube_get(&link_->sound_seq) : 0u; }
    uint64_t soundHitNs() const { return link_ != nullptr ? link_->sound_hit_ns : 0u; }
    void gap(uint32_t us) { if (link_ == nullptr) return; tube_set(&link_->gap_us, us); tube_set(&link_->gap_seq, tube_get(&link_->gap_seq) + 1u); }

    // ----- the sound (audio thread) -----
    // Everything expensive happened in the stage. Here it is a copy out of the ring and nothing else: no allocating,
    // no waiting, no files. An empty ring is silence, not a stall.
    // `block` goes first: the stage waits on `rate`, and wants to know how big a bite we take before it writes anything.
    void rate(int r, int block)
    {
        if (link_ == nullptr) return;
        tube_set(&link_->block, (uint32_t)(block > 0 ? block : 0));
        tube_set(&link_->rate, (uint32_t)(r > 0 ? r : 0));
    }
    void play(float* const* outs, int chans, int frames, float level)
    {
        if (link_ == nullptr || outs == nullptr || chans < 1 || frames <= 0) return;
        // How far ahead of us the stage has to splice a new hit in depends on our block. prepare() says what the host
        // expects; this is here in case a bigger one turns up anyway.
        if ((uint32_t)frames > tube_get(&link_->block)) tube_set(&link_->block, (uint32_t)frames);
        const uint32_t taken = __atomic_load_n(&link_->taken, __ATOMIC_RELAXED);   // only we move it
        uint32_t have = tube_get(&link_->filled) - taken;
        if (have > TUBE_SOUND) { have = 0; flowing_ = false; }                     // the stage restarted mid-flight, or stopped
        const uint32_t n = have < (uint32_t)frames ? have : (uint32_t)frames;
        if (level > 0)
            for (uint32_t i = 0; i < n; ++i)
            {
                const float* s = &link_->sound[((taken + i) & (TUBE_SOUND - 1u)) * 2];
                outs[0][i] += s[0] * level;
                if (chans > 1) outs[1][i] += s[1] * level;
            }
        tube_set(&link_->taken, taken + n);
        // A ring that has never been filled is the stage not up yet, and nothing was lost. Only count what we drop
        // once it has been keeping up with us.
        if (n == (uint32_t)frames) flowing_ = true;
        else if (flowing_) tube_set(&link_->starved, tube_get(&link_->starved) + 1u);
    }
    uint32_t starved() const { return link_ != nullptr ? tube_get(&link_->starved) : 0u; }
    bool flowing_ = false;   // the ring has been keeping up with us, so a short block now means sound was lost
    void heard(const uint8_t* m) { send(TUBE_HEARD, m[0] << 16 | m[1] << 8 | m[2]); }
    bool linked() const { return link_ != nullptr; }

    // ----- any thread ---------------------------------------------------------------------
    uint32_t info(int note) const { return link_ ? tube_get(&link_->info[note]) : 0u; }
    uint32_t lengthMs(int note) const { return link_ && note >= 0 ? tube_get(&link_->length_ms[note]) : 0u; }   // 0: not known yet
    double frameMs(int note) const { return link_ && note >= 0 ? tube_get(&link_->frame_us[note]) / 1e3 : 0; }
    int trying() const { return ready() ? (int)tube_get(&link_->trying) - 1 : -1; }   // the note its play button on the page is playing, or -1
    bool busy() const { return ready() && tube_get(&link_->busy) != 0; }
    uint32_t demo() const { return link_ ? tube_get(&link_->demo) : 0u; }
    uint32_t viewSeq() const { return link_ ? tube_get(&link_->view_seq) : 0u; }
    template <typename T> bool view(const T tube_view::*what, T& to) const   // one part of what the VIDEOS page shows
    {
        for (int i = 0; link_ != nullptr && i < 50; ++i) if (tube_read(&link_->view_seq, &to, &(link_->view.*what), sizeof(T), nullptr)) return true;
        return false;
    }

    uint32_t fetchSeq() const { return link_ ? tube_get(&link_->fetch_seq) : 0u; }
    bool fetch(tube_fetch& to) const   // how Download from YouTube is doing
    {
        for (int i = 0; link_ != nullptr && i < 50; ++i) if (tube_read(&link_->fetch_seq, &to, &link_->fetch, sizeof to, nullptr)) return true;
        return false;
    }

    Status status() const { return (Status)status_.load(std::memory_order_relaxed); }
    uint32_t shown() const { return link_ ? tube_get(&link_->shown) : 0; }
    int lastMs() const { return link_ ? (int)((tube_get(&link_->last_us) + 500) / 1000) : 0; }

private:
    bool ready() const { return link_ != nullptr && tube_get(&link_->state) == TUBE_READY; }
    void send(uint32_t kind, int scene)
    {
        if (!ready()) return;
        timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);   // reads a clock page, no system call
        tube_push(link_, kind, (uint32_t)scene, (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec);
    }

    static int high(int fd)   // out of the way of 0 to 3, and closed in every other child of the MPC app
    {
        if (fd < 0) return fd;
        const int h = fcntl(fd, F_DUPFD_CLOEXEC, 10);
        ::close(fd);
        return h;
    }

    bool openShared()
    {
        if (link_ != nullptr) return true;
#if defined(__linux__)
        shared_ = high((int)syscall(SYS_memfd_create, "mpc-tube", 1u /* MFD_CLOEXEC */));
#else
        char name[32];
        std::snprintf(name, sizeof name, "/mpctube.%d.%x", (int)getpid(), (unsigned)(uintptr_t)this);
        const int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0) shm_unlink(name);
        shared_ = high(fd);
#endif
        if (shared_ < 0 || ftruncate(shared_, sizeof(tube_link)) != 0) return false;
        void* p = mmap(nullptr, sizeof(tube_link), PROT_READ | PROT_WRITE, MAP_SHARED, shared_, 0);
        if (p == MAP_FAILED) return false;
        link_ = static_cast<tube_link*>(p);   // zeroed by the system
        link_->magic = TUBE_MAGIC;
        link_->version = TUBE_VERSION;
        link_->video = 1;
        return true;
    }

    static void* entry(void* self) { static_cast<StageLink*>(self)->run(); return nullptr; }

    void nap(int ms)   // until stop() or the time is up. Called with the mutex held
    {
        timespec t;
        clock_gettime(CLOCK_REALTIME, &t);
        t.tv_nsec += (long)ms * 1000000;
        t.tv_sec += t.tv_nsec / 1000000000;
        t.tv_nsec %= 1000000000;
        if (!quit_) pthread_cond_timedwait(&wake_, &mutex_, &t);
    }

    void run()
    {
#if defined(__linux__)
        sched_param normal{};
        pthread_setschedparam(pthread_self(), SCHED_OTHER, &normal);   // we may have been started by a real-time thread
        cpu_set_t set;
        CPU_ZERO(&set);
        for (int c = 0; c < 3; ++c) CPU_SET(c, &set);                  // the MPC keeps MIDI and audio on 3 to 7
        sched_setaffinity(0, sizeof set, &set);
#endif
        const std::string content = mpc::detail::computePluginFolder() + "/Content/";
        const std::string program = content + "mpctube-stage";
        int tries = 0, wait = 0;
        bool givenUp = false, video = true;
        pthread_mutex_lock(&mutex_);
        while (!quit_)
        {
            const bool videoNow = tube_get(&link_->video) != 0;
            if (videoNow && !video) { givenUp = false; tries = 0; wait = 0; }   // switching Video off and on tries again
            video = videoNow;
            if (child_ > 0)
            {
                int code = 0;
                if (gone(code))
                {
                    tube_set(&link_->state, TUBE_STARTING);
                    wait = 10;
                    switch (code)
                    {
                        case TUBE_EXIT_BUSY:      status_.store(Elsewhere); wait = 20; break;   // the other one may leave
                        case TUBE_EXIT_NO_SCREEN: status_.store(NoScreen); givenUp = true; break;
                        case TUBE_EXIT_SCREEN:    status_.store(ScreenTrouble); givenUp = true; break;
                        case TUBE_EXIT_MEMORY:    status_.store(NoMemory); givenUp = true; break;
                        default:                  if (++tries >= 3) { status_.store(Crashing); givenUp = true; }
                                                  else status_.store(Loading);
                    }
                }
                else if (tube_get(&link_->state) == TUBE_READY) status_.store(Ready);
                else if (status() != Elsewhere) status_.store(Loading);
            }
            else if (wait > 0) --wait;
            else if (!givenUp && processing_.load(std::memory_order_relaxed) && !launch(program, content))
            {
                status_.store(NoFile);
                givenUp = true;
            }
            nap(100);
        }
        pthread_mutex_unlock(&mutex_);
        dismiss();
    }

    // The child is ours and nobody else waits for it, unless the MPC app ignores SIGCHLD: then it just vanishes.
    bool gone(int& code)
    {
        int st = 0;
        const pid_t r = waitpid(child_, &st, WNOHANG);
        if (r == 0 || (r < 0 && errno == EINTR)) return false;
        code = r == child_ && WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        child_ = -1;
        ::close(lifeline_);
        lifeline_ = -1;
        return true;
    }

    void dismiss()
    {
        if (child_ <= 0) return;
        ::close(lifeline_);   // that's its cue
        lifeline_ = -1;
        const timespec tick{0, 5000000};
        int st;
        for (int i = 0; i < 100; ++i)
        {
            if (waitpid(child_, &st, WNOHANG) != 0) { child_ = -1; return; }
            nanosleep(&tick, nullptr);
        }
        kill(child_, SIGKILL);   // the system takes its picture off the screen
        waitpid(child_, &st, 0);
        child_ = -1;
    }

    bool launch(const std::string& program, const std::string& content)
    {
        int p[2];
        if (pipe(p) != 0) return false;
        const int theirs = high(p[0]);
        lifeline_ = high(p[1]);
        char pid[16];
        std::snprintf(pid, sizeof pid, "%d", (int)getpid());
        char* argv[] = { const_cast<char*>("mpctube-stage"), pid, const_cast<char*>(content.c_str()), nullptr };
        char path[] = "PATH=/usr/bin:/bin";
        std::string tests[4];                                 // only the tests set these
        const char* const names[4] = { "MPCTUBE_DRY", "MPCTUBE_DRIVES", "MPCTUBE_COPIES", "MPCTUBE_CODE_WAIT" };
        char* envp[6] = { path };
        for (int i = 0, n = 1; i < 4; ++i)
            if (const char* v = std::getenv(names[i])) { tests[i] = std::string(names[i]) + "=" + v; envp[n++] = &tests[i][0]; }

        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        posix_spawn_file_actions_adddup2(&fa, theirs, 0);
        posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_adddup2(&fa, shared_, 3);
        posix_spawnattr_t at;
        posix_spawnattr_init(&at);
        sigset_t none, all;
        sigemptyset(&none);
        sigfillset(&all);
        sigdelset(&all, SIGKILL);
        sigdelset(&all, SIGSTOP);
        posix_spawnattr_setsigmask(&at, &none);
        posix_spawnattr_setsigdefault(&at, &all);
        short flags = POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF;
#if defined(__linux__)
        sched_param normal{};
        posix_spawnattr_setschedpolicy(&at, SCHED_OTHER);
        posix_spawnattr_setschedparam(&at, &normal);
        flags |= POSIX_SPAWN_SETSCHEDULER;
#endif
        posix_spawnattr_setflags(&at, flags);

        tube_set(&link_->state, TUBE_STARTING);
        pid_t child = -1;
        int e = posix_spawn(&child, program.c_str(), &fa, &at, argv, envp);
#if defined(__linux__)
        if (e == EACCES)   // a drive that doesn't allow running programs, or a lost "executable" mark: run it from memory
        {
            const int m = high(copyToMemory(program));
            char self[32];
            std::snprintf(self, sizeof self, "/proc/self/fd/%d", m);
            if (m >= 0) { e = posix_spawn(&child, self, &fa, &at, argv, envp); ::close(m); }
        }
#endif
        posix_spawn_file_actions_destroy(&fa);
        posix_spawnattr_destroy(&at);
        ::close(theirs);
        if (e != 0)
        {
            mpc::log("MPC Tube: can't start %s: %s", program.c_str(), std::strerror(e));
            ::close(lifeline_);
            lifeline_ = -1;
            return false;
        }
        child_ = child;
        return true;
    }

#if defined(__linux__)
    static int copyToMemory(const std::string& file)
    {
        std::vector<uint8_t> bytes;
        if (!mpc::readFile(file, bytes) || bytes.empty()) return -1;
        const int m = (int)syscall(SYS_memfd_create, "mpctube-stage", 1u);
        for (size_t at = 0; m >= 0 && at < bytes.size();)
        {
            const ssize_t n = ::write(m, bytes.data() + at, bytes.size() - at);
            if (n <= 0) { ::close(m); return -1; }
            at += (size_t)n;
        }
        return m;
    }
#endif

    tube_link* link_ = nullptr;
    int shared_ = -1, lifeline_ = -1;
    pid_t child_ = -1;
    pthread_t thread_{};
    pthread_mutex_t mutex_ = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t wake_ = PTHREAD_COND_INITIALIZER;
    bool running_ = false, quit_ = false;
    std::atomic<bool> processing_{false};
    std::atomic<int> status_{Waiting};
};

// Plays the real plugin like the MPC would, with the real stage program on a pretend screen. Run it with test.sh.
//   pads_test PLUGIN.dylib
#include "mpc_plugin.h"
#include "tube_link.h"
#include <chrono>
#include <csignal>
#include <dlfcn.h>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++bad; }
static bool playing = false;
static VstTimeInfo info;
static VstIntPtr host(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float)
{
    if (op == audioMasterVersion) return 2400;
    if (op == audioMasterGetTime) { std::memset(&info, 0, sizeof info); info.sampleRate = 44100; info.flags = playing ? kVstTransportPlaying : 0; return (VstIntPtr)&info; }
    return 0;
}
enum { Video = 1, After = 2, Note = 3, Assign = 7, Forget = 11, Status = 12, Info = 13 };

struct Mpc
{
    AEffect* e;
    double worst = 0;
    explicit Mpc(void* lib)
    {
        auto main = (AEffect * (*)(audioMasterCallback)) dlsym(lib, "VSTPluginMain");
        e = main(host);
        call(effOpen); call(effSetSampleRate, 0, nullptr, 44100); call(effSetBlockSize, 128); call(effMainsChanged, 1);
    }
    ~Mpc() { if (e) close(); }
    void close() { call(effMainsChanged, 0); call(effClose); e = nullptr; }
    VstIntPtr call(int op, VstIntPtr v = 0, void* p = nullptr, float f = 0, int i = 0) { return e->dispatcher(e, op, i, v, p, f); }
    std::string text(int i) { char b[256] = ""; call(effGetParamDisplay, 0, b, 0, i); return b; }
    void set(int i, float v) { e->setParameter(e, i, v); }
    void block(int note = -1)   // one 128-frame block, in real time
    {
        if (note >= 0)
        {
            VstMidiEvent m{}; m.type = kVstMidiType; m.byteSize = sizeof m;
            m.midiData[0] = (char)0x90; m.midiData[1] = (char)note; m.midiData[2] = 100;
            VstEvents ev{}; ev.numEvents = 1; ev.events[0] = (VstEvent*)&m;
            call(effProcessEvents, 0, &ev);
        }
        float l[128], r[128]; float* out[2] = { l, r };
        auto t = std::chrono::steady_clock::now();
        e->processReplacing(e, nullptr, out, 128);
        worst = std::max(worst, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t).count());
        for (float s : l) if (s != 0) { check(false, "stays silent"); break; }
        std::this_thread::sleep_for(std::chrono::microseconds(2900));
    }
    void run(int ms) { for (int i = 0; i < ms * 10 / 30; ++i) block(); }
    bool until(const char* status, int ms) { for (int i = 0; i < ms / 3; ++i) { block(); if (text(Status) == status) return true; } std::printf("      status: %s\n", text(Status).c_str()); return false; }
};
static int children() { FILE* p = popen(("pgrep -P " + std::to_string(getpid()) + " -f mpctube-stage").c_str(), "r"); int n = 0, x; pid_t last = 0; while (fscanf(p, "%d", &x) == 1) { ++n; last = x; } pclose(p); return n ? last : 0; }

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    void* lib = dlopen(argv[1], RTLD_NOW);
    if (!lib) { std::printf("%s\n", dlerror()); return 2; }
    std::vector<uint8_t> saved;
    {
        Mpc m(lib);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        check(children() == 0, "no video program before the MPC starts using the plugin");
        check(m.until("Ready. Hit a pad", 20000), "gets ready");

        // four new pads, in an odd scale, as on the XL
        const int pads[4] = { 28, 33, 31, 40 };
        for (int p : pads) { m.block(p); m.run(300); }
        check(m.text(Note) == "Note 28, E0" && m.text(Note + 3) == "Note 40, E1", "the first four pads get the four scenes");
        m.block(99); m.run(100);
        check(m.text(Note) == "Note 28, E0", "a fifth pad changes nothing");
        for (int i = 0; i < 24; ++i) { m.block(pads[(i * 7) % 4]); m.run(137); }
        check(m.text(Info).rfind("Last cut took", 0) == 0, "reports the last cut");

        // tap a scene, hit a pad. Pad 33 moves from scene 2 to scene 1
        m.set(Assign, 1); m.run(20);
        check(m.text(Status) == "Hit the pad for Night Drive", "asks for a pad");
        m.set(Assign + 2, 1); m.run(20);
        check(m.text(Status) == "Hit the pad for Levels" && m.e->getParameter(m.e, Assign) == 0, "tapping another scene switches to it");
        m.set(Assign + 2, 0); m.run(20);
        check(m.text(Status) == "Ready. Hit a pad", "tapping it again cancels");
        m.set(Assign, 1); m.run(10); m.block(33); m.run(20);
        check(m.text(Note) == "Note 33, A0" && m.text(Note + 1) == "No pad yet" && m.text(Status) == "Ready. Hit a pad", "the pad moves to the tapped scene");

        void* chunk = nullptr;
        const VstIntPtr n = m.call(effGetChunk, 0, &chunk);
        saved.assign((uint8_t*)chunk, (uint8_t*)chunk + n);

        // a second one on another track waits its turn, then takes over
        Mpc two(lib);
        check(two.until("Already on another track", 6000), "a second copy steps aside");
        m.set(Video, 0); m.run(30);
        check(m.text(Status) == "Video is off", "video off");
        m.set(Video, 1); m.run(30);
        m.close();
        check(two.until("Ready. Hit a pad", 20000), "and takes over when the first is removed");
        m.worst > 0 ? std::printf("      slowest audio block %.0f us\n", m.worst) : 0;
        check(two.call(effSetChunk, (VstIntPtr)saved.size(), saved.data()) == 1, "loads a saved project");
        two.run(30);
        check(two.text(Note) == "Note 33, A0" && two.text(Note + 3) == "Note 40, E1", "with its pads");

        // a crash: it comes back by itself
        const int pid = children();
        kill(pid, SIGKILL); two.run(300);
        check(two.until("Ready. Hit a pad", 20000) && children() != pid, "restarts after a crash");

        // the screen comes back when it should, and only then
        const std::string mark = std::string(std::getenv("MPCTUBE_DRY")) + "/covered";
        auto covered = [&] { return access(mark.c_str(), F_OK) == 0; };
        two.block(33); two.run(300); check(covered(), "a hit covers the screen");
        two.run(2300);               check(!covered(), "and the screen comes back when the scene ends");
        two.set(After, 0.5f); two.block(33); two.run(2600); check(covered(), "Loop keeps playing");
        two.block(33); two.run(150); check(!covered(), "the same pad again stops it");
        two.set(After, 1.0f); two.block(40); two.run(2600); check(covered(), "Hold keeps the last picture");
        playing = true; two.run(30); two.block(40); two.run(150); check(covered(), "while playing, the same pad starts it again");
        playing = false; two.run(150); check(!covered(), "STOP brings the screen back");
        two.block(33); two.run(150); two.set(Video, 0); two.run(150); check(!covered(), "so does Video off");
        two.block(33); two.run(150); check(!covered(), "and then pads leave the screen alone");
        two.set(Forget, 1); two.run(20);
        check(two.text(Note) == "No pad yet" && two.e->getParameter(two.e, Forget) == 0, "forgets the pads");
        const auto t = std::chrono::steady_clock::now();
        two.close();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        std::printf("      closing took %.0f ms\n", ms);
        check(ms < 500 && children() == 0, "closing takes the video program with it");
    }
    std::printf(bad ? "%d FAILED\n" : "all good\n", bad);
    if (bad) return 1;

    // last: the MPC app dies without a word. test.sh checks that nothing is left running
    Mpc* gone = new Mpc(lib);
    gone->until("Ready. Hit a pad", 20000);
    gone->block(50);
    std::fflush(stdout);
    kill(getpid(), SIGKILL);
}

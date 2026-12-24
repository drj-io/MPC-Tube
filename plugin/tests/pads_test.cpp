// Plays the real plugin like the MPC would, with the real stage program on a pretend screen. Run it with test.sh.
//   pads_test PLUGIN.dylib scenes|folders|old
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
enum { Video = 1, After = 2, Note = 3, Forget = 11, Status = 12, Info = 13, Row = 14, RowName = 22, RowLength = 30, RowKind = 38, Where = 46, Page = 47,
       Browsing = 48, Change = 49, Up = 50, Use = 51, Prev = 52, Next = 53, Card = 54, CardNote = 70, CardName = 86, CardsPage = 102, CardsPrev = 103, CardsNext = 104, Clear = 105,
       Preview = 106, ShowFull = 107, ShowPreview = 108, ShowOff = 109, Scroll = 110, Scrolls = 111, CardMore = 112 };
enum { Dim = 1, Folder = 2, Film = 3, UpRow = 4 };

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
    float get(int i) { return e->getParameter(e, i); }
    void tap(int i) { set(i, get(i) < .5f ? 1.f : 0.f); }   // what the MPC does when you tap a button
    int kind(int row) { return row < 0 ? -1 : (int)std::lround(get(RowKind + row) * 4); }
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
static std::string where()   // which part of the pretend screen is covered: x y width height, the way the MPC draws it
{
    char b[64] = "";
    if (FILE* f = fopen((std::string(std::getenv("MPCTUBE_DRY")) + "/covered").c_str(), "r")) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
    return b;
}
static bool covered() { return !where().empty(); }
template <typename F> static bool wait(Mpc& m, int ms, F ok) { for (int i = 0; i < ms / 3; ++i) { m.block(); if (ok()) return true; } return false; }
static std::vector<uint8_t> save(Mpc& m) { void* c = nullptr; const VstIntPtr n = m.call(effGetChunk, 0, &c); return std::vector<uint8_t>((uint8_t*)c, (uint8_t*)c + n); }
static std::string ours(const std::vector<uint8_t>& s) { const std::string t(s.begin(), s.end()); const size_t at = t.rfind("TUBE"); return at == std::string::npos ? "" : t.substr(at); }   // without the parameters: some only count
static bool load(Mpc& m, std::vector<uint8_t>& s) { return m.call(effSetChunk, (VstIntPtr)s.size(), s.data()) == 1; }
static int row(Mpc& m, const std::string& name) { for (int i = 0; i < 8; ++i) if (m.text(RowName + i) == name) return i; return -1; }
static bool tapRow(Mpc& m, const std::string& name) { if (!wait(m, 2000, [&] { return row(m, name) >= 0; })) { std::printf("      no row %s\n", name.c_str()); return false; } m.tap(Row + row(m, name)); m.run(60); return true; }
static int card(Mpc& m, const std::string& note) { for (int i = 0; i < 16; ++i) if (m.text(CardNote + i) == note) return i; return -1; }
static std::string cardName(Mpc& m, const std::string& note) { const int c = card(m, note); if (c < 0) return "none"; const std::string more = m.text(CardMore + c); return m.text(CardName + c) + (more == " " ? "" : " " + more); }
static bool ready(Mpc& m, const std::string& note, int ms = 15000) { return wait(m, ms, [&] { const int c = card(m, note); if (c < 0) return false; const std::string t = m.text(CardMore + c); return t != "Waiting" && t != "Not found" && t != "Can't play" && t != "Drive full" && t.rfind("Copying", 0) != 0; }); }

static void scenes(void* lib, bool full)
{
    std::vector<uint8_t> saved;
    {
        Mpc m(lib);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        check(children() == 0, "no video program before the MPC starts using the plugin");
        check(m.until("Ready. Hit a pad", 30000), "gets ready, scenes and all");

        check(m.text(CardNote) == "Hit a pad" && m.text(CardName) == "Night Drive" && m.text(CardName + 1) == "Mirror Ball" && m.text(CardName + 2) == "Levels" && m.text(CardName + 3) == "Tunnel" && m.text(CardName + 4) == " ", "shows the four scenes before any pad is hit");
        {
            Mpc other(lib);   // choosing which pad gets which
            other.run(60);
            other.tap(Card + 3); other.run(30);
            check(other.get(Card + 3) == 1 && other.text(Status) != "Tap a pad here first", "a scene can be tapped");
            other.block(50); other.run(30);
            check(cardName(other, "D2").rfind("Tunnel", 0) == 0 && other.text(CardName + 1) == "Night Drive" && other.text(CardName + 4) == " ", "and the next pad gets it. The other three stay");
            other.block(51); other.run(30);
            check(cardName(other, "D#2").rfind("Night Drive", 0) == 0, "after that they go in order again");
        }
        const int pads[4] = { 28, 33, 31, 40 };   // an odd scale, as on the XL
        for (int p : pads) { m.block(p); m.run(300); }
        check(cardName(m, "E0") == "Night Drive" && cardName(m, "E1") == "Tunnel" && cardName(m, "A0") == "Mirror Ball", "the first four pads get the four scenes");
        check(m.text(CardNote) == "E0" && m.text(CardNote + 1) == "G0" && m.text(CardNote + 3) == "E1", "and are listed from low to high");
        m.block(99); m.run(100);
        check(card(m, "D#6") < 0 && m.text(Status) == "Nothing on that pad yet", "a fifth pad gets nothing, and says so");
        for (int i = 0; i < 24; ++i) { m.block(pads[(i * 7) % 4]); m.run(137); }
        check(m.text(Info).rfind("Last cut took", 0) == 0, "reports the last cut");
        saved = save(m);

        // a second one on another track waits its turn, then takes over
        Mpc two(lib);
        check(two.until("Already on another track", 6000), "a second copy steps aside");
        m.set(Video, 0); m.run(2700);
        check(m.text(Status) == "Video is off", "video off");
        m.set(Video, 1); m.run(30);
        m.close();
        check(two.until("Ready. Hit a pad", 8000), "and takes over when the first is removed");
        std::printf("      slowest audio block %.0f us\n", m.worst);
        check(load(two, saved), "loads a saved project");
        two.run(200);
        check(cardName(two, "A0") == "Mirror Ball" && ready(two, "E1"), "with its pads");
        check(ours(save(two)) == ours(saved) && ours(saved).size() > 100, "and saving it again gives the same pads");

        const int pid = children();
        kill(pid, SIGKILL); two.run(300);
        check(two.until("Ready. Hit a pad", 8000) && children() != pid, "restarts after a crash");
        check(ready(two, "A0"), "and gets its pads back");
        two.run(200);

        two.block(28); two.run(300); check(covered(), "a hit covers the screen");
        two.run(2300);               check(!covered(), "and the screen comes back when the video ends");
        two.set(After, 0.5f); two.block(28); two.run(2600); check(covered(), "Loop keeps playing");
        two.block(28); two.run(150); check(!covered(), "the same pad again stops it");
        two.set(After, 1.0f); two.block(40); two.run(2600); check(covered(), "Hold keeps the last picture");
        playing = true; two.run(30); two.block(40); two.run(150); check(covered(), "while playing, the same pad starts it again");
        playing = false; two.run(150); check(!covered(), "STOP brings the screen back");
        // Full, Preview and Off
        check(two.get(ShowFull) == 1 && two.get(ShowPreview) == 0 && two.get(ShowOff) == 0, "Video starts at Full");
        two.block(40); two.run(150); check(where() == "0 0 800 1280", "which covers the whole screen");
        two.tap(ShowPreview); two.run(150);
        check(where() == "78 32 240 384" && two.get(Video) == 1 && two.get(Preview) == 1 && two.get(ShowFull) == 0 && two.get(ShowPreview) == 1, "Preview shrinks a playing video into the corner");
        two.run(2300); two.tap(ShowFull); two.run(150); check(where() == "0 0 800 1280", "Full makes it big again, even when it stands still");
        two.tap(ShowPreview); two.run(60); two.block(28); two.run(150); check(where() == "78 32 240 384", "and the next pad plays in the corner");
        two.tap(ShowPreview); two.run(60); check(two.get(ShowPreview) == 1 && covered(), "tapping the lit one changes nothing");
        two.tap(ShowOff); two.run(150); check(!covered() && two.get(Video) == 0 && two.get(ShowOff) == 1, "Off takes it away");
        two.set(Video, 1); two.run(30); check(two.get(ShowPreview) == 1, "the buttons follow a knob, and Preview is remembered");
        two.tap(ShowFull); two.run(30);
        two.block(28); two.run(150); two.set(Video, 0); two.run(150); check(!covered(), "Video off brings the screen back");
        two.block(28); two.run(150); check(!covered(), "and then pads leave the screen alone");
        two.set(Forget, 1); two.run(20);
        check(card(two, "E0") >= 0 && two.text(Status) == "Tap again to clear them all", "Clear all asks first");
        two.set(Forget, 1); two.run(20);
        check(card(two, "E0") < 0 && two.e->getParameter(two.e, Forget) == 0 && two.text(CardName) == "Night Drive" && two.text(CardNote) == "Hit a pad", "clears the pads, and offers the scenes again");
        const auto t = std::chrono::steady_clock::now();
        two.close();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        std::printf("      closing took %.0f ms\n", ms);
        check(ms < 500 && children() == 0, "closing takes the video program with it");
    }
    (void)full;
}

static void folders(void* lib)
{
    std::vector<uint8_t> saved;
    const std::string card1 = std::getenv("MPCTUBE_CARD");
    {
        Mpc m(lib);
        m.until("Ready. Hit a pad", 30000);
        check(m.text(Where) == "No folder yet", "starts without a folder");
        m.tap(Change); m.run(100);
        check(m.text(Where) == "Pick a drive" && row(m, "CARD") == 0 && row(m, "STICK") == 1, "Change folder lists the drives");
        tapRow(m, "CARD");
        check(m.text(Where) == "CARD" && row(m, "Up one folder") == 0 && m.kind(0) == UpRow && row(m, "Empty") == 1 && row(m, "Videos") == 2 && m.kind(2) == Folder, "a tap opens a drive, with Up one folder at the top");
        tapRow(m, "Videos");
        check(m.text(Where) == "Videos" && m.kind(row(m, "More")) == Folder && m.kind(row(m, "clip 1")) == Dim, "and a folder. Its videos show, but can't be tapped yet");
        tapRow(m, "More"); tapRow(m, "Up one folder");
        check(m.text(Where) == "Videos", "Up one folder goes back up");
        tapRow(m, "Up one folder"); tapRow(m, "Up one folder");
        check(m.text(Where) == "Pick a drive" && row(m, "Up one folder") < 0, "all the way to the drives, where it stops");
        tapRow(m, "CARD"); tapRow(m, "Videos");
        m.tap(Use); m.run(100);
        check(m.get(Browsing) == 0 && row(m, "More") < 0 && row(m, "Up one folder") < 0 && row(m, "clip 1") >= 0, "Use this folder shows only its videos");
        check(row(m, "clip 2") == row(m, "clip 1") + 1 && row(m, "clip 7") == 7 && row(m, "clip 10") < 0, "clip 7 comes before clip 10");
        check(m.text(CardName) == " ", "and the built-in scenes step aside");
        check(m.text(Page) == "1 to 8 of 10" && m.get(Scrolls) == 1 && m.get(Scroll) == 1, "eight at a time, with the slider at the top");
        bool mac = false; for (int p = 0; p < 2; ++p) { for (int i = 0; i < 8; ++i) mac |= m.text(RowName + i).find("._") != std::string::npos || m.text(RowName + i) == "notes"; for (int k = 100; k-- > 0;) { m.set(Scroll, (float)k / 100); m.block(); } m.run(60); }
        check(!mac && m.text(Page) == "3 to 10 of 10", "dragging it down shows the rest. Hidden Mac files and other files stay out");
        check(m.get(Scroll) == 0, "and it stays where the finger left it");
        m.set(Scroll, 1); m.run(60); check(m.text(Page) == "1 to 8 of 10", "and back up");
        check(wait(m, 3000, [&] { return m.text(RowLength + row(m, "clip 1")) == "0:01"; }), "shows how long each one is");
        check(wait(m, 3000, [&] { const int r = row(m, "broken"); return r >= 0 && m.kind(r) == Dim && m.text(RowLength + r) == "Can't play"; }), "and which can't be played");

        // tap a video, hit pads
        tapRow(m, "clip 1");
        check(m.text(Status) == "Now hit the pads to put it on" && m.get(Row + row(m, "clip 1")) == 1, "a tapped video waits for pads");
        m.block(36); m.run(40); check(m.text(Status) == "It's on C1. Hit more pads", "a pad takes it");
        m.block(37); m.run(40); check(!covered(), "without covering the page");
        tapRow(m, "clip 2"); m.block(38); m.run(40);
        tapRow(m, "clip 2"); m.run(2700);
        check(m.text(Status) == "Ready. Hit a pad", "tapping it again is done");
        check(cardName(m, "C1") == "clip 1" && cardName(m, "C#1") == "clip 1" && cardName(m, "D1") == "clip 2", "one video on two pads, another on a third");
        check(ready(m, "C1") && ready(m, "C#1") && ready(m, "D1"), "copies get made");
        m.run(100);
        for (int n : { 36, 38, 37, 38, 36 }) { m.block(n); m.run(200); }
        check(covered(), "and they play");
        m.block(60); m.run(60); check(card(m, "C3") < 0, "with a folder chosen, other pads stay empty");

        // long names, accents, the next page
        const std::string longName = "\xc3\x9cn\xc3\xafversal vid..." "file name";
        bool found = false;
        for (int p = 0; p < 2 && !found; ++p) { for (int i = 0; i < 8; ++i) { const std::string t = m.text(RowName + i); if (t.find("...") != std::string::npos) { found = t.size() <= 31 && t.rfind("\xc3\x9cn\xc3\xaf", 0) == 0; m.tap(Row + i); m.run(60); m.block(40); m.run(60); m.tap(Row + i); break; } } if (!found) { m.set(Scroll, 0); m.run(60); } }
        check(found && ready(m, "E1"), "a long name with accents is shortened, and plays");

        saved = save(m);
        m.tap(Card + card(m, "C#1")); m.run(30);
        check(m.get(Card + card(m, "C#1")) == 1, "a tap selects a pad");
        m.tap(Clear); m.run(60); check(card(m, "C#1") < 0 && card(m, "C1") >= 0, "Clear pad clears that one");
        m.tap(Card + 0); m.run(30);
        check(load(m, saved), "loads the project"); m.run(100);
        { Mpc again(lib); m.tap(Card + card(m, "D1")); m.run(30); std::vector<uint8_t> with = save(m); load(again, with); again.run(60);
          int lit = 0; for (int i = 0; i < 16; ++i) lit += again.get(Card + i) == 1;
          check(lit == 1 && again.get(Card + card(again, "D1")) == 1, "a selected pad is still selected after loading"); }
        check(cardName(m, "C#1") == "clip 1" && m.text(Where) == "Videos", "with pads and folder");
        check(m.text(Status).rfind("Ready", 0) == 0 || m.text(Status) == "Pad cleared", "and no button counts as tapped");
        std::printf("      slowest audio block %.0f us\n", m.worst);
    }
    {
        // the card is gone, and one file moved to a folder in use
        rename((card1 + "/Videos/clip 1.mp4").c_str(), (card1 + "/Videos/gone.mp4").c_str());
        Mpc m(lib);
        load(m, saved);
        m.until("Ready. Hit a pad", 5000);
        check(wait(m, 3000, [&] { const int c = card(m, "C1"); return c >= 0 && m.text(CardMore + c) == "Not found"; }), "a missing file says so");
        check(ready(m, "D1"), "and the other pads still work");
        m.block(36); m.run(60); check(m.text(Status) == "Not ready yet. See PADS" && !covered(), "hitting it does nothing but say so");
        m.block(38); m.run(200); check(covered(), "the others play");
        rename((card1 + "/Videos/gone.mp4").c_str(), (card1 + "/Videos/clip 1.mp4").c_str());
        check(ready(m, "C1", 6000), "it comes back when the file does");
        check(wait(m, 4000, [&] { return row(m, "clip 1") >= 0; }), "and so does the list");
    }
}

static void put32(std::vector<uint8_t>& o, uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back((uint8_t)(v >> (8 * i))); }
static void old(void* lib)   // a project saved by version 0.1: parameters only
{
    std::vector<uint8_t> s = { 'M', 'P', 'C', 'P' };
    put32(s, 1); put32(s, 5);
    const std::pair<const char*, float> values[5] = { { "after", 1 }, { "note1", 36 }, { "note2", 38 }, { "note3", -1 }, { "note4", 41 } };
    for (auto& v : values) { s.push_back((uint8_t)std::strlen(v.first)); s.insert(s.end(), v.first, v.first + std::strlen(v.first)); uint32_t b; std::memcpy(&b, &v.second, 4); put32(s, b); }
    put32(s, 0);
    Mpc m(lib);
    check(load(m, s), "opens a project from version 0.1");
    m.until("Ready. Hit a pad", 5000);
    check(ready(m, "F1"), "ready to play");
    check(cardName(m, "C1") == "Night Drive" && cardName(m, "D1") == "Mirror Ball" && cardName(m, "F1") == "Tunnel" && m.text(CardNote + 3) == "Hit a pad" && m.text(CardName + 3) == "Levels", "with the same scenes on the same pads");
    std::vector<uint8_t> now = save(m);
    for (size_t cut = 0; cut < now.size(); cut += 7) { std::vector<uint8_t> part(now.begin(), now.begin() + (long)cut); load(m, part); }
    m.run(50);
    check(true, "survives damaged projects");
    m.block(36); m.run(100);
    // last: the MPC app dies without a word. test.sh checks that nothing is left running
    std::printf(bad ? "%d FAILED\n" : "all good\n", bad);
    std::fflush(stdout);
    if (!bad) kill(getpid(), SIGKILL);
}

int main(int argc, char** argv)
{
    if (argc != 3) return 2;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    void* lib = dlopen(argv[1], RTLD_NOW);
    if (!lib) { std::printf("%s\n", dlerror()); return 2; }
    const std::string part = argv[2];
    if (part == "scenes") scenes(lib, true); else if (part == "folders") folders(lib); else if (part == "old") old(lib); else return 2;
    std::printf(bad ? "%d FAILED\n" : "all good\n", bad);
    return bad != 0;
}

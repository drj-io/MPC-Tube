// Plays the real plugin like the MPC would, with the real stage program on a pretend screen. Run it with test.sh.
//   pads_test PLUGIN.dylib scenes|screen|folders|looks|styles|layers|wheel|tries|loops|loading|get|old
#include "mpc_plugin.h"
#include "tube_link.h"
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <dlfcn.h>
#include <set>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++bad; }
static bool playing = false;
static double beat = 0;
static VstTimeInfo info;
static VstIntPtr host(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float)
{
    if (op == audioMasterVersion) return 2400;
    if (op == audioMasterGetTime) { std::memset(&info, 0, sizeof info); info.sampleRate = 44100; info.ppqPos = beat; info.flags = (playing ? kVstTransportPlaying : 0) | kVstPpqPosValid; return (VstIntPtr)&info; }
    return 0;
}
enum { Video = 1, After = 2, Note = 3, Forget = 11, Status = 12, Info = 13, Row = 14, RowName = 22, RowLength = 30, RowKind = 38, Where = 46, Page = 47,
       Browsing = 48, Change = 49, Up = 50, Use = 51, Prev = 52, Next = 53, Card = 54, CardNote = 70, CardName = 86, CardsPage = 102, CardsPrev = 103, CardsNext = 104, Clear = 105,
       Preview = 106, ShowFull = 107, ShowPreview = 108, ShowOff = 109, Scroll = 110, Scrolls = 111, CardMore = 112,
       TouchY = 129, Title = 130, Start = 131, Stop = 132, Speed = 133, Color = 134, Dark = 135, Zoom = 136, PosX = 137, PosY = 138, Style = 139, Reverse = 140,
       FlipX = 141, FlipY = 142, Invert = 143, Fit = 144, Nudge = 145, Copy = 157, Paste = 158, Reset = 159, Center = 160, SetA1 = 161, Layer = 162, Group = 163, Amount = 164, Soft = 165, Key = 166, Behind = 167, Step = 168, PadPlace = 181, PadName = 182, PadMore = 183, PadInfo = 184, Turn = 185, Press = 186, Pointer = 187, ListAt = 188, Spot = 189, Undo = 190, Low = 191, High = 192, StepMore = 193, CardPlay = 197, CardFilled = 213, Try = 229, Hue = 230, Loops = 231, HueStep = 232, Way = 236, Sound = 239, SoundStep = 240, SoundAll = 242, SoundAllStep = 243, Semi = 245, SemiStep = 246, Fine = 248, FineStep = 249, PadTurn = 251, AllStop = 252, Corner = 253, RandomPlay = 254, RandomLook = 255, LoopLen = 256, LoopStep = 257 };
enum { Dim = 1, Folder = 2, Film = 3, UpRow = 4 };

struct Mpc
{
    AEffect* e;
    double worst = 0, work = 0;   // the slowest block: by the clock, and the plugin's own work without waiting for a busy Mac
    static double cpu() { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e6 + t.tv_nsec / 1e3; }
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
    void off(int note) { block(note, true); }
    void allOff() { block(123, false, true); }   // what the MPC sends on STOP
    void block(int note = -1, bool off = false, bool controller = false, int also = -1)   // one 128-frame block, in real time. also: a second note in the same block
    {
        for (int n : { note, also }) if (n >= 0)
        {
            VstMidiEvent m{}; m.type = kVstMidiType; m.byteSize = sizeof m;
            m.midiData[0] = (char)(controller ? 0xB0 : off ? 0x80 : 0x90); m.midiData[1] = (char)n; m.midiData[2] = 100;
            VstEvents ev{}; ev.numEvents = 1; ev.events[0] = (VstEvent*)&m;
            call(effProcessEvents, 0, &ev);
        }
        float l[128], r[128]; float* out[2] = { l, r };
        auto t = std::chrono::steady_clock::now();
        const double c = cpu();
        e->processReplacing(e, nullptr, out, 128);
        work = std::max(work, cpu() - c);
        worst = std::max(worst, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t).count());
        for (float s : l) { const float a = s < 0 ? -s : s; if (a > loud) loud = a; }
        if (loud > 0 && !mayHear) { check(false, "stays silent"); mayHear = true; }   // once is enough to say it
        std::this_thread::sleep_for(std::chrono::microseconds(2900 * pace));
    }
    void run(int ms) { for (int i = 0; i < ms * 10 / 30; ++i) block(); }
    float loud = 0;        // the loudest sample since it was last put back to 0
    bool mayHear = false;  // this part of the tests expects sound
    int pace = 1;          // 2 drains the sound ring at half the wall clock's speed, so what follows the sound halves too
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
static int spot(Mpc& m) { return (int)std::lround(m.get(Spot) * 16); }   // the lit place in the small grid, 0 for none
static int row(Mpc& m, const std::string& name) { for (int i = 0; i < 8; ++i) if (m.text(RowName + i) == name) return i; return -1; }
static bool tapRow(Mpc& m, const std::string& name) { if (!wait(m, 2000, [&] { return row(m, name) >= 0; })) { std::printf("      no row %s\n", name.c_str()); return false; } m.tap(Row + row(m, name)); m.run(60); return true; }
static int cell(Mpc& m, const std::string& note)   // turns to the pad's bank, and says where it is
{
    static const char* names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const size_t at = note.find_first_of("-0123456789");
    int n = 0; while (note.substr(0, at) != names[n]) ++n;
    n = ((std::atoi(note.c_str() + at) + 2) * 12 + n + 128 - 36) % 128;
    const char bank = (char)('A' + n / 16);
    for (int i = 0; i < 8 && m.text(CardsPage).back() != bank; ++i) { m.tap(m.text(CardsPage).back() < bank ? CardsNext : CardsPrev); m.run(20); }
    char want[16]; std::snprintf(want, sizeof want, "%c%02d ", bank, n % 16 + 1);
    if (m.text(CardNote + n % 16) != want + note) { std::printf("FAIL  %s is labelled %s\n", note.c_str(), m.text(CardNote + n % 16).c_str()); ++bad; }
    return n % 16;
}
static void none(Mpc& m)   // no pad selected
{
    const std::string at = m.text(PadPlace);
    if (at != "No pad") { m.tap(Card + cell(m, at.substr(4))); m.run(30); }
}
static bool freeRow(Mpc& m, const std::string& name) { none(m); return tapRow(m, name); }   // so the video waits for pads
static int card(Mpc& m, const std::string& note) { const int c = cell(m, note); return m.text(CardName + c) == " " || m.text(CardMore + c) == "Hit a pad" ? -1 : c; }
// The name alone. A card that is still being made says so underneath, and which video is on a pad is not that question:
static std::string cardName(Mpc& m, const std::string& note) { const int c = card(m, note); return c < 0 ? "none" : m.text(CardName + c); }
static std::string cardLine(Mpc& m, const std::string& note) { const int c = card(m, note); if (c < 0) return "none"; const std::string more = m.text(CardMore + c); return m.text(CardName + c) + (more == " " ? "" : " " + more); }   // and what it says underneath, for a message when a check fails
static bool ready(Mpc& m, const std::string& note, int ms = 15000) { return wait(m, ms, [&] { const int c = card(m, note); if (c < 0) return false; const std::string t = m.text(CardMore + c); return t != "Waiting" && t != "Not found" && t != "Can't play" && t != "Drive full" && t.rfind("Loading", 0) != 0; }); }

static void scenes(void* lib)
{
    std::vector<uint8_t> saved;
    {
        Mpc m(lib);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        check(children() == 0, "no video program before the MPC starts using the plugin");
        check(m.until("Ready. Hit a pad", 30000), "gets ready, scenes and all");

        check(m.text(CardsPage) == "Bank A" && m.text(CardNote) == "A01 C1" && m.text(CardNote + 15) == "A16 D#2" && m.text(CardMore) == "Hit a pad" && m.text(CardName) == "Night Drive" && m.text(CardName + 1) == "Mirror Ball" && m.text(CardName + 2) == "Levels" && m.text(CardName + 3) == "Tunnel" && m.text(CardName + 4) == " ", "shows the four scenes before any pad is hit");
        {
            Mpc other(lib);   // lining up with the pads
            other.run(60);
            check(other.text(CardNote) == "A01 C1" && other.text(CardNote + 15) == "A16 D#2", "A01 is C1 to begin with, like a drum program");
            other.block(36); other.run(30); other.block(37); other.run(60);
            other.tap(SetA1); other.run(300); other.block(74); other.run(30);
            check(other.text(CardsPage) == "Bank A" && other.text(CardNote) == "A01 D4" && other.text(CardName) == "Night Drive" && other.text(CardName + 1) == "Mirror Ball" && other.get(Card + 1) == 1 && spot(other) == 2 && other.text(PadPlace) == "A02 D#4" && !covered(), "Set A1 takes the next pad as A01. What's on the page stays there");
            std::vector<uint8_t> s = save(other); Mpc again(lib); load(again, s); again.run(60); check(again.text(CardNote) == "A01 D4" && again.text(CardName) == "Night Drive", "and the project remembers");
            playing = true; other.run(20); other.tap(SetA1); other.run(20); other.block(50); other.run(30); playing = false;
            for (int i = 0; i < 8; ++i) { other.tap(CardsPrev); other.run(10); }
            check(other.text(CardNote) == "A01 D4", "but never takes it from a sequence");
            Mpc third(lib);   // a project from 0.3.2
            third.run(30); third.block(48); third.run(20); third.block(50); third.run(60);
            s = save(third); const std::string t(s.begin(), s.end()); const size_t at = t.rfind("TUBE"); s[at + 4] = 1;
            s.back() = 48;
            load(again, s); again.run(60);
            check(again.text(CardsPage) == "Bank A" && cardName(again, "C1").rfind("Night Drive", 0) == 0 && cardName(again, "D1").rfind("Mirror Ball", 0) == 0 && again.get(Card + 2) == 1, "a project from version 0.3.2 comes down to the drum pads");
        }
        {
            Mpc other(lib);   // choosing which pad gets which
            other.run(60);
            other.tap(Card + 3); other.run(30);
            check(other.get(Card + 3) == 1 && other.text(Status) != "Tap a pad here first", "a scene can be tapped");
            other.block(50); other.run(30);
            check(cardName(other, "D2").rfind("Tunnel", 0) == 0 && other.text(CardName) == "Night Drive" && other.text(CardName + 2) == "Levels" && other.text(CardName + 3) == " ", "and the next pad gets it. The other three stay");
            other.block(51); other.run(30);
            check(cardName(other, "D#2").rfind("Night Drive", 0) == 0, "after that they go in order again");
            other.block(37); other.run(30);
            check(cardName(other, "C#1").rfind("Levels", 0) == 0, "or the one shown on the pad you hit");
            other.tap(Card); other.run(30); other.tap(Card + 7); other.run(60);
            check(cardName(other, "G1").rfind("Mirror Ball", 0) == 0 && other.get(Card + 7) == 1 && !covered(), "tapping an empty pad puts the chosen scene there");
            other.tap(Card + 9); other.run(30); check(other.text(CardName + 9) == " " && other.get(Card + 9) == 1 && other.get(Card + 7) == 0 && other.text(PadPlace) == "A10 A1" && spot(other) == 10 && other.text(PadName) == "Nothing on it yet.", "with nothing chosen, an empty pad is just selected");
            other.tap(Card + 9); other.run(30); check(other.get(Card + 9) == 0 && other.text(PadPlace) == "No pad" && spot(other) == 0, "and tapping it again lets go");
            cell(other, "C-2"); cell(other, "B0"); cell(other, "G8"); cell(other, "C1");
        }
        const int pads[4] = { 28, 33, 31, 40 };   // an odd scale, as on the XL
        for (int p : pads) { m.block(p); m.run(300); }
        check(cardName(m, "E0") == "Night Drive" && cardName(m, "E1") == "Tunnel" && cardName(m, "A0") == "Mirror Ball", "the first four pads get the four scenes");
        check(cell(m, "E1") == 4 && cell(m, "E0") == 8 && m.text(CardsPage) == "Bank H", "each in its own place, as on the MPC's drum pads");
        m.block(99); m.run(100);
        check(m.text(Status) == "Nothing on that pad yet" && m.text(CardsPage) == "Bank D" && card(m, "D#6") < 0, "a fifth pad gets nothing, and says so");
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
        std::printf("      slowest audio block %.0f us, of which %.0f its own work\n", m.worst, m.work);
        check(load(two, saved), "loads a saved project");
        two.run(200);
        check(cardName(two, "A0") == "Mirror Ball" && ready(two, "E1"), "with its pads");
        check(ours(save(two)) == ours(saved) && ours(saved).size() > 100, "and saving it again gives the same pads");

        const int pid = children();
        kill(pid, SIGKILL); two.run(300);
        check(two.until("Ready. Hit a pad", 8000) && children() != pid, "restarts after a crash");
        check(ready(two, "A0"), "and gets its pads back");
        two.block(40); two.run(300); check(covered(), "which play");
    }
}

static void screen(void* lib)   // what covers the screen, and what gives it back
{
    {
        Mpc two(lib);
        two.until("Ready. Hit a pad", 30000);
        for (int p : { 28, 33, 31, 40 }) { two.block(p); two.run(60); }   // the same four pads as in scenes()
        two.allOff(); two.run(150);
        two.block(28); two.run(300); check(covered(), "a hit covers the screen");
        two.run(2300);               check(!covered(), "and the screen comes back when the video ends");
        two.set(After, 0.5f); two.block(28); two.run(2600); check(covered(), "Loop keeps playing");
        two.block(28); two.run(2600); check(covered(), "the same pad again doesn't stop it"); two.allOff(); two.run(150); check(!covered(), "STOP does");
        two.set(After, 1.0f); two.block(40); two.run(2600); check(covered(), "Hold keeps the last picture");
        playing = true; two.run(30); two.block(40); two.run(150); check(covered(), "while playing, the same pad starts it again");
        playing = false; two.run(150); check(!covered(), "STOP brings the screen back");
        // An All stop pad: it holds no video, and hitting it gives the screen back, as STOP does
        none(two); two.tap(AllStop); two.run(30);
        check(two.text(Status) == "Tap a pad here first", "All stop wants a pad first");
        const int stopper = cell(two, "C1");   // nothing on it: the scenes are on four other pads
        two.tap(Card + stopper); two.run(30);
        two.tap(AllStop); two.run(60);
        check(two.text(CardName + stopper) == "All stop" && two.get(AllStop) == 1 && two.text(Status) == "A01 stops every video", "an empty pad can be made one");
        check(two.text(PadName) == "All stop" && two.get(CardFilled + stopper) == 0, "which every page says, and it has no play button");
        two.block(28); two.run(300); check(covered(), "a video plays");
        two.block(36); two.run(200);
        check(!covered() && two.text(Status) == "Stopped every video", "and hitting that pad takes it away");
        playing = true; two.run(30);
        two.block(28); two.run(300); check(covered(), "the same from a sequence");
        two.block(36); two.run(200); check(!covered(), "where a pad is the only way to stop without the page");
        playing = false; two.run(60);
        {
            std::vector<uint8_t> kept = save(two);
            Mpc back(lib); back.run(60); load(back, kept); back.run(150);
            check(back.text(CardName + stopper) == "All stop", "the project remembers it");
        }
        two.tap(Card + cell(two, "E0")); two.run(30); two.tap(AllStop); two.run(60);
        check(two.text(Status) == "Clear that pad first" && cardName(two, "E0") == "Night Drive" && two.get(AllStop) == 0, "a pad with a video keeps it");
        cell(two, "C1"); two.tap(Card + stopper); two.run(30); two.tap(Clear); two.run(60);
        check(two.text(CardName + stopper) == " " && two.get(AllStop) == 0 && two.text(Status) == "Pad cleared", "and Clear takes it off again");
        // Full, Preview and Off
        check(two.get(ShowFull) == 1 && two.get(ShowPreview) == 0 && two.get(ShowOff) == 0, "Video starts at Full");
        two.block(40); two.run(150); check(where() == "0 0 800 1280", "which covers the whole screen");
        two.tap(ShowPreview); two.run(150);
        check(where() == "78 32 240 384" && two.get(Video) == 1 && two.get(Preview) == 1 && two.get(ShowFull) == 0 && two.get(ShowPreview) == 1, "Preview shrinks a playing video into the corner");
        // and the preview plays in whichever corner you tap on its window. The picture standing still has to move too
        two.set(Corner, 0); two.run(150); check(where() == "482 32 240 384", "which moves to the top left");
        two.set(Corner, 1.f / 3); two.run(150); check(where() == "482 864 240 384", "the top right");
        two.set(Corner, 1); two.run(150);
        check(where() == "78 864 240 384" && two.text(Status) == "Preview plays lower right", "and the lower right, which it says");
        two.set(Corner, 2.f / 3); two.run(150); check(where() == "78 32 240 384", "lower left is where our own pages draw the window");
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
        check(card(two, "E0") < 0 && two.e->getParameter(two.e, Forget) == 0 && two.text(CardName) == "Night Drive" && two.text(CardMore) == "Hit a pad", "clears the pads, and offers the scenes again");
        const auto t = std::chrono::steady_clock::now();
        two.close();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        std::printf("      closing took %.0f ms\n", ms);
        check(ms < 500 && children() == 0, "closing takes the video program with it");
    }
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
        freeRow(m, "clip 1");
        check(m.text(Status) == "Now hit a pad to put it on" && m.get(Row + row(m, "clip 1")) == 1, "a tapped video waits for pads");
        m.block(36); m.run(40); check(m.text(Status) == "On A01. More? Hit empty pads", "a pad takes it");
        m.block(37); m.run(40); check(!covered(), "without covering the page");
        freeRow(m, "clip 2"); m.block(38); m.run(40);
        freeRow(m, "clip 2"); m.run(100);
        check(m.get(Row + row(m, "clip 2")) == 0 && m.until("Ready. Hit a pad", 15000), "tapping it again is done");
        check(cardName(m, "C1") == "clip 1" && cardName(m, "C#1") == "clip 1" && cardName(m, "D1") == "clip 2", "one video on two pads, another on a third");
        check(ready(m, "C1") && ready(m, "C#1") && ready(m, "D1"), "copies get made");
        m.run(100);
        for (int n : { 36, 38, 37, 38, 36 }) { m.block(n); m.run(200); }
        check(covered(), "and they play");
        m.block(60); m.run(60); check(card(m, "C3") < 0, "with a folder chosen, other pads stay empty");
        m.block(36); m.run(60); check(m.text(CardsPage) == "Bank A", "a hit turns to that pad's bank");

        // long names, accents, the next page
        const std::string longName = "\xc3\x9cn\xc3\xafversal vid..." "file name";
        bool found = false; none(m);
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
          check(lit == 1 && again.get(Card + card(again, "D1")) == 1, "a selected pad is still selected after loading");
          m.tap(CardsNext); m.run(30); with = save(m); load(again, with); again.run(60);
          check(again.text(CardsPage) == "Bank B" && again.text(Title).rfind("A03 D1", 0) == 0, "also with another bank on the page");
          cell(m, "C1"); }
        check(cardName(m, "C#1") == "clip 1" && m.text(Where) == "Videos", "with pads and folder");
        check(m.text(Status).rfind("Ready", 0) == 0 || m.text(Status) == "Pad cleared", "and no button counts as tapped");
        std::printf("      slowest audio block %.0f us, of which %.0f its own work\n", m.worst, m.work);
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

static void touch(Mpc& m, double row) { m.set(TouchY, (float)(1.0 - row * 62 / 488)); }   // a finger, this many rows down the list
static void looks(void* lib)
{
    const char *whole = "0 0 800 1280", *corner = "78 32 240 384";
    std::vector<uint8_t> saved;
    {
        Mpc m(lib);
        m.until("Ready. Hit a pad", 30000);
        m.tap(Change); m.run(60); tapRow(m, "CARD"); tapRow(m, "Videos"); m.tap(Use); m.run(100);

        // a finger on the list
        touch(m, 1.4); m.run(20); touch(m, 1.45); m.run(400);
        check(m.get(Row + 1) == 1, "a tap on the list picks that row");
        touch(m, 1.45); m.run(400); check(m.get(Row + 1) == 0, "and a tap on the very same spot lets it go");
        touch(m, 5); m.run(10); for (double y = 5; y > 2.9; y -= .1) { touch(m, y); m.block(); } m.run(300);
        check(m.text(Page) == "3 to 10 of 10" && m.get(Scroll) < .01f, "dragging up scrolls down, and takes the slider along");
        bool any = false; for (int i = 0; i < 8; ++i) any |= m.get(Row + i) == 1;
        check(!any, "without picking anything");
        for (double y = 2; y < 6; y += .1) { touch(m, y); m.block(); } m.run(300);
        check(m.text(Page) == "1 to 8 of 10", "and back");

        // one video on many pads
        wait(m, 3000, [&] { return m.kind(row(m, "clip 1")) == Film; });
        touch(m, row(m, "clip 1") + .4); m.run(400);
        for (int n = 36; n <= 47; ++n) { m.block(n); m.run(20); }
        check(m.text(Status) == "On A12. More? Hit empty pads", "one video on twelve pads");
        check(ready(m, "B1"), "ready");
        m.block(47); m.run(150); check(where() == whole, "a pad that already has the video plays it, even now");
        playing = true; m.run(30); freeRow(m, "clip 2"); m.block(47); m.run(60);
        check(cardName(m, "B1") == "clip 1", "while a sequence plays, nothing gets replaced");
        playing = false; m.run(60); m.block(48); m.run(3800);
        check(m.get(Row + row(m, "clip 2")) == 1, "the video stays chosen for 4 seconds after the last pad");
        none(m); wait(m, 1500, [&] { return m.get(Row + row(m, "clip 2")) == 0; });   // a busy computer gets a moment more
        if (m.get(Row + row(m, "clip 2")) != 0 || cardName(m, "C2") != "clip 2") std::printf("      row %d lit %g, C2 has \"%s\", status \"%s\"\n", row(m, "clip 2"), m.get(Row + row(m, "clip 2")), cardLine(m, "C2").c_str(), m.text(Status).c_str());
        check(m.get(Row + row(m, "clip 2")) == 0 && cardName(m, "C2") == "clip 2", "a few seconds after the last pad, the video lets go by itself");
        m.run(1200);

        // settings, each on its own pad. test.sh compares the pictures
        auto pad = [&](int n) { m.block(n); m.run(40); playing = true; m.run(10); playing = false; m.run(60); };   // select it, then STOP
        pad(36); check(m.text(Title) == "A01 C1  clip 1" && m.text(Start) == "0:00.00" && m.text(Stop) == "0:01.00" && m.text(Speed) == "100%", "the pages show the pad that was hit");
        check(!covered(), "nothing on screen");
        m.set(FlipX, 1); m.run(100); check(where() == corner, "a change shows in the corner");
        m.run(1500); check(!covered(), "for a moment");
        m.set(FlipX, 0); m.run(60);
        pad(37); check(m.get(FlipX) == 0, "each pad has its own settings"); m.set(FlipX, 1); m.run(30);
        pad(38); m.set(FlipY, 1); m.run(30);
        pad(39); check(m.get(FlipY) == 0, "really"); m.set(Invert, 1); m.run(30);
        pad(40); m.set(Color, 0); m.run(30); check(m.text(Color) == "0%", "black and white");
        pad(41); for (int i = 0; i <= 20; ++i) { m.set(Start, (float)i / 40); m.run(12); } m.run(150);
        check(where() == corner && m.text(Start) == "0:00.50", "moving the start shows where it is");
        m.tap(Nudge + 1); m.run(100); check(m.text(Start) == "0:00.53", "one picture further");
        m.tap(Nudge); m.run(100); check(m.text(Start) == "0:00.50", "and back");
        m.set(Stop, .1f); m.run(500); check(m.text(Stop) == "0:00.53", "the stop stays behind the start");
        m.set(Stop, 1); m.run(500);
        pad(42); m.tap(Reverse); m.run(30);
        pad(43); m.set(Zoom, .5f); m.run(30); check(m.text(Zoom) == "200%", "zoom");
        pad(44); m.set(Zoom, .5f); m.set(PosX, 1); m.run(30);
        pad(45); m.set(Zoom, .5f); m.set(PosY, 1); m.run(30);
        m.run(1400);
        for (int n = 36; n <= 45; ++n) { m.block(n); m.run(200); }
        m.run(1200); check(!covered(), "one shot stops at the end");

        pad(46); check(m.text(Hue) == "0\u00b0", "hue"); m.set(Hue, .75f); m.run(100); check(where() == corner && m.text(Hue) == "+90\u00b0", "turns the colors"); m.tap(HueStep); m.run(60); check(m.text(Hue) == "+85\u00b0", "minus");
        m.set(Hue, 0); m.run(400); m.tap(HueStep); m.run(60); check(m.text(Hue) == "-180\u00b0", "all the way round"); m.set(Hue, .505f); m.run(400); check(m.text(Hue) == "0\u00b0", "and it finds zero by itself"); m.set(Hue, .25f); m.run(400);
        pad(43); check(m.text(Hue) == "0\u00b0", "on its own pad only"); saved = save(m);
        std::printf("      slowest audio block %.0f us, of which %.0f its own work\n", m.worst, m.work);
    }
    Mpc m(lib);
    check(load(m, saved), "loads the project");
    check(ready(m, "D1") && m.text(Title) == "A08 G1  clip 1" && m.text(Zoom) == "200%", "with the selected pad's settings");
    m.block(41); m.run(150); check(m.text(Start) == "0:00.50", "and the others'");
    m.block(46); m.run(60); check(m.text(Hue) == "-90\u00b0", "hue too");
}

static void loops(void* lib)   // how often a loop goes round, and which way
{
    Mpc m(lib);
    m.until("Ready. Hit a pad", 30000);
    m.tap(Change); m.run(60); tapRow(m, "CARD"); tapRow(m, "Videos"); m.tap(Use); m.run(100);
    wait(m, 3000, [&] { return m.kind(row(m, "clip 1")) == Film; });
    freeRow(m, "clip 1"); for (int n : { 36, 37, 38, 39 }) { m.block(n); m.run(20); } freeRow(m, "clip 1");
    check(ready(m, "C1") && ready(m, "D#1"), "ready");
    auto pad = [&](int n) { m.block(n); m.run(40); playing = true; m.run(10); playing = false; m.run(60); };   // select it, then STOP

    // how many times a loop goes round. The video lasts a second
    pad(36); m.set(Style, 1.f / 3); m.run(60); check(m.text(Loops) == "Endless", "a loop goes on and on");
    m.tap(HueStep + 3); m.run(30); m.tap(HueStep + 3); m.run(400); check(m.text(Loops) == "2", "or as often as you say"); m.run(1200); m.allOff(); m.run(60);
    m.block(36); m.run(1600); check(covered(), "twice: it's still there in the second round"); m.run(700); check(!covered(), "and gone after it");
    m.block(36); m.run(1500); m.block(36); m.run(1000); check(covered(), "a second hit starts it over, and the count too"); m.run(1400); check(!covered(), "so it ends two rounds after that");
    m.block(36); m.run(300); m.tap(HueStep + 3); m.run(2100); check(covered(), "one more, while it plays"); m.run(1000); check(!covered(), "counts at once");
    { std::vector<uint8_t> two = save(m); Mpc again(lib); load(again, two); again.run(100); check(again.text(Loops) == "3", "the project remembers it"); }
    m.set(Style, 1); m.run(30); m.block(36); m.run(3400); check(covered(), "While held doesn't count"); m.off(36); m.run(100); check(!covered(), "it lets go when you do");
    m.set(Loops, 0); m.run(30); m.tap(HueStep + 2); m.run(60); check(m.text(Loops) == "Endless", "back to endless"); m.set(Style, 0); m.run(400);

    // Bounce goes there and back, so it takes twice as long
    pad(37); m.set(Way, 1); m.run(400); check(m.get(Reverse) == 0, "bounce"); m.allOff(); m.run(60);
    m.block(37); m.run(1500); check(covered(), "a one-shot is on its way back after one length"); m.run(650); check(!covered(), "and gone after two");
    m.set(Style, 1.f / 3); m.tap(HueStep + 3); m.run(30); m.tap(HueStep + 3); m.run(400); const std::string times = m.text(Loops); m.allOff(); m.run(60);
    check(times == "2", "there and back is one loop"); m.block(37); m.run(2800); check(covered(), "twice"); m.run(1400); check(!covered(), "is four lengths");
    m.set(Style, 2.f / 3); m.run(400); m.allOff(); m.run(60); m.block(37); m.run(2400); check(covered(), "Freeze keeps the last picture, which is the first one"); m.allOff(); m.run(60);
    // the picture on Start and Stop is right too, and turning round while it plays is no trouble
    m.set(Style, 1.f / 3); m.set(Loops, 0); m.run(400); m.block(37); m.run(500);
    for (int i = 0; i < 12; ++i) { m.set(Way, (float)(i % 3) / 2); m.run(90 + 40 * (i % 4)); } check(covered(), "changing direction while it plays"); m.allOff(); m.run(60);
    m.set(Way, .5f); m.run(400); check(m.get(Reverse) == 1 && m.text(Way) == "Backwards", "backwards"); m.set(Reverse, 0); m.run(400); check(m.get(Way) == 0, "the old button still works"); m.set(Way, 1); m.run(400);
    m.tap(Copy); m.run(30); pad(38); check(m.get(Way) == 0, "each pad has its own"); m.tap(Paste); m.run(400); check(m.get(Way) == 1 && m.get(Style) > .3f, "Paste brings it along");
    { std::vector<uint8_t> s = save(m); Mpc again(lib); load(again, s); again.run(100); check(again.get(Way) == 1 && again.text(Speed) == "100%", "and so does the project"); }
    // Loop length: the first time round plays the whole trim, every one after that a shorter piece at its end
    const char* corner = "78 32 240 384";
    pad(39); m.run(400);
    check(m.text(LoopLen) == "0:01.00", "Loop length starts as the whole trim");
    m.set(LoopLen, .5f); m.run(150);
    check(where() == corner && m.text(LoopLen) == "0:00.50", "moving it shows the picture the loop starts at");
    m.tap(LoopStep); m.run(100); const std::string shorter = m.text(LoopLen);
    m.tap(LoopStep + 1); m.run(150);
    check(shorter == "0:00.47" && m.text(LoopLen) == "0:00.50", "and a step is one picture");
    m.set(Style, 1.f / 3); m.run(30); m.tap(HueStep + 3); m.run(30); m.tap(HueStep + 3); m.run(400);
    check(m.text(Loops) == "2", "two times round"); m.allOff(); m.run(60);
    m.block(39); m.run(1100); check(covered(), "the whole second, then half of one");
    m.run(900); check(!covered(), "so two times round is over in a second and a half");
    m.set(LoopLen, 1); m.run(400); check(m.text(LoopLen) == "0:01.00", "all of it again"); m.allOff(); m.run(60);
    m.block(39); m.run(1400); check(covered(), "and then two times round");
    m.run(1100); check(!covered(), "takes two whole seconds");
    m.set(LoopLen, .25f); m.run(400);
    std::vector<uint8_t> kept = save(m);   // the same instance takes it back: a second stage would find the screen busy
    m.set(LoopLen, 1); m.run(400);
    check(load(m, kept), "loads the project");
    check(wait(m, 15000, [&] { return m.text(LoopLen) == "0:00.25"; }), "which remembers the loop length");
    m.set(LoopLen, 1); m.run(400); m.set(Style, 0); m.run(60); m.set(Loops, 0); m.run(60); m.allOff(); m.run(60);

    // A bounce with a loop length runs forwards to the trim's end, then there and back over the piece. It does not
    // bounce the whole trim first, which would take a second longer before the piece ever came round.
    pad(39); m.run(200);   // the project load above chose its own pad
    m.set(Way, 1); m.run(400); check(m.get(Reverse) == 0 && m.text(Way) == "Bounce", "bounce");
    m.set(LoopLen, .5f); m.run(150); check(m.text(LoopLen) == "0:00.50", "over half of it");
    m.set(Style, 1.f / 3); m.run(30); m.tap(HueStep + 3); m.run(30); m.tap(HueStep + 3); m.run(400);
    check(m.text(Loops) == "2", "two times round"); m.allOff(); m.run(60);
    m.block(39); m.run(1400); check(covered(), "a second forwards, then there and back over the half");
    m.run(600); check(!covered(), "which is over in two, not the three and a half a whole bounce first would take");
    m.set(Way, 0); m.run(60); m.set(LoopLen, 1); m.run(400); m.set(Style, 0); m.run(60); m.set(Loops, 0); m.run(60); m.allOff(); m.run(60);

    /* Backwards with a loop length loops the pictures at the end of what you see, which backwards is the trim's own
     * start, so the repeat carries on from where the first time through left off instead of jumping to the far end.
     * The marker is where a repeat begins: nine pictures of the thirty, so the ninth from the start, not the ninth
     * from the stop. It is the last marker this part shows, so test.sh judges peek.gray against that picture. */
    pad(39); m.run(200);
    m.set(Style, 1.f / 3); m.run(60); m.set(Loops, 0); m.run(60);
    m.set(Way, .5f); m.run(400); check(m.text(Way) == "Backwards", "backwards, with a loop length");
    m.set(LoopLen, .3f); m.run(500);
    check(where() == corner && m.text(LoopLen) == "0:00.30", "which marks where the repeat begins");
    m.allOff(); m.run(1500);   // let the marker go before the hits below, so peek.gray stays this one

    // a hit picture for test.sh to look at: a pad that bounces starts at its start
    m.allOff(); m.run(60); m.block(36); m.run(100); m.block(38); m.run(200); m.allOff(); m.run(60);
    std::printf("      slowest audio block %.0f us, of which %.0f its own work\n", m.worst, m.work);
}

static void styles(void* lib)   // copy and paste, the play styles, and everything that stops a video
{
    const char* whole = "0 0 800 1280";
    {
        Mpc m(lib);
        m.until("Ready. Hit a pad", 30000);
        m.tap(Change); m.run(60); tapRow(m, "CARD"); tapRow(m, "Videos"); m.tap(Use); m.run(100);
        wait(m, 3000, [&] { return m.kind(row(m, "clip 1")) == Film; });
        freeRow(m, "clip 1"); for (int n : { 36, 37, 46, 47 }) { m.block(n); m.run(20); } freeRow(m, "clip 1");
        check(ready(m, "B1"), "ready");
        auto pad = [&](int n) { m.block(n); m.run(40); playing = true; m.run(10); playing = false; m.run(60); };   // select it, then STOP
        pad(37); m.set(FlipX, 1); m.run(30);

        // copy, paste, reset
        pad(37); m.tap(Copy); m.run(30); check(m.text(Status) == "Copied. Hit a pad, then Paste", "copies a pad's settings");
        pad(46); m.tap(Paste); m.run(60); check(m.get(FlipX) == 1 && cardName(m, "A#1") == "clip 1", "and pastes them on another");
        check(m.text(Status) == "Settings pasted", "and says so");
        m.set(Start, .25f); m.run(400); const std::string from = m.text(Start);
        m.tap(Copy); m.run(30); m.block(40); m.run(60);   // an empty pad: hit it, or tap it on the page
        check(m.get(Card + 4) == 1 && card(m, "E1") < 0 && m.text(Status) == "Empty. Tap Paste to fill it" && m.text(PadPlace) == "A05 E1", "hitting an empty pad selects it");
        m.tap(Reset); m.tap(Copy); m.run(30); check(m.text(Status) == "Nothing on that pad yet", "there's nothing to copy or reset on it");
        m.tap(Paste); m.run(60); check(cardName(m, "E1") == "clip 1" && m.get(Card + 4) == 1 && m.text(Status) == "Pasted on A05", "Paste puts the video there");
        check(ready(m, "E1"), "ready"); m.run(400); check(m.get(FlipX) == 1 && from != "-" && m.text(Start) == from, "with its settings, start and stop too");
        m.run(1500); m.block(40); m.run(150); check(covered(), "and it plays"); playing = true; m.run(10); playing = false; m.run(60);
        m.tap(Card + 5); m.run(30); check(m.get(Card + 5) == 1 && m.get(Card + 4) == 0, "tapping one on the page selects it");
        m.call(effMainsChanged, 0); m.call(effMainsChanged, 1); m.run(60); check(m.get(Card + 5) == 1, "it stays selected when the MPC restarts its plugins");
        m.tap(Paste); m.run(60); check(cardName(m, "F1") == "clip 1", "and Paste works there too");
        m.tap(Clear); m.run(60); check(card(m, "F1") < 0 && m.get(Card + 5) == 1, "a cleared pad stays selected");
        m.tap(Paste); m.run(60); check(cardName(m, "F1") == "clip 1", "so Clear and then Paste replaces its video");
        // another video on one of several pads with their own start and stop. The others are only played, and keep everything
        const std::string start = m.text(Start), stop = m.text(Stop);
        const std::vector<uint8_t> three = save(m);
        freeRow(m, "clip 2"); m.block(41); m.run(60);
        check(cardName(m, "F1") == "clip 2" && m.text(Status) == "On A06 now. Undo is on PADS", "a tapped video replaces one pad's video");
        m.block(40); m.run(60); m.block(46); m.run(60);
        check(cardName(m, "E1") == "clip 1" && cardName(m, "A#1") == "clip 1" && m.get(Row + row(m, "clip 2")) == 0, "and the next pads just play, straight away");
        pad(40); check(m.text(Start) == start && start != "0:00.00" && m.text(Stop) == stop, "with their start and stop untouched");
        m.tap(Undo); m.run(60); check(cardName(m, "F1") == "clip 1" && m.text(PadPlace) == "A06 F1" && m.text(Status) == "A06 is back as it was", "Undo brings the old video back");
        check(ready(m, "F1"), "ready"); m.run(400); check(m.text(Start) == start && m.text(Stop) == stop, "and its start and stop");
        const auto pads = [&](const std::vector<uint8_t>& s) { const std::string o = ours(s); return o.substr(0, o.size() - 2); };   // without which pad is selected
        check(pads(save(m)) == pads(three), "so every pad is as it was");
        freeRow(m, "clip 2"); m.block(42); m.run(40); m.block(40); m.run(60); m.block(43); m.run(60);
        check(cardName(m, "F#1") == "clip 2" && cardName(m, "E1") == "clip 1" && m.text(CardName + 7) == " ", "after an empty pad, a hit on a full one ends it too");
        freeRow(m, "clip 2"); m.run(21000); check(m.get(Row + row(m, "clip 2")) == 0, "a video nobody puts on a pad lets go by itself");
        m.tap(Undo); m.run(60); m.tap(Forget); m.run(30); m.tap(Forget); m.run(60); check(card(m, "E1") < 0 && card(m, "C1") < 0, "Clear all");
        m.tap(Undo); m.run(60); check(pads(save(m)) == pads(three) && m.text(Status) == "Your pads are back", "and Undo brings them all back");
        cell(m, "C1"); check(ready(m, "E1") && ready(m, "A#1") && ready(m, "B1") && ready(m, "C#1") && ready(m, "C1") && ready(m, "F1"), "ready");
        // the VIDEOS page works on the selected pad
        const auto lit = [&] { std::string s; for (int i = 0; i < 8; ++i) if (m.get(Row + i) == 1) s += m.text(RowName + i) + ";"; return s; };
        pad(40); check(lit() == "clip 1;" && m.text(PadName) == "clip 1", "VIDEOS shows the selected pad's video");
        tapRow(m, "clip 2"); check(cardName(m, "E1") == "clip 2" && lit() == "clip 2;" && m.text(PadPlace) == "A05 E1" && m.text(Status) == "On A05 now. Undo is on PADS", "a tap on another changes it, and the pad stays selected");
        m.block(41); m.run(60); m.block(46); m.run(60); check(cardName(m, "F1") == "clip 1" && cardName(m, "A#1") == "clip 1" && lit() == "clip 1;", "the next pads just play, and show theirs");
        pad(40); check(ready(m, "E1"), "ready"); m.set(Start, .5f); m.run(400); check(m.text(Start) == "0:00.75", "the new video's start can be set");
        tapRow(m, "clip 1"); check(cardName(m, "E1") == "clip 1", "changing back"); m.run(400); check(m.text(Start) == start && m.text(Stop) == stop, "brings its old start and stop");
        tapRow(m, "clip 2"); m.run(400); check(m.text(Start) == "0:00.75", "either way");
        tapRow(m, "clip 2"); check(m.text(Status) == "It's on A05 already" && lit() == "clip 2;", "tapping the one it has changes nothing"); m.run(100); check(m.text(Start) == "0:00.75", "really");
        playing = true; m.run(30); tapRow(m, "clip 1"); check(cardName(m, "E1") == "clip 1", "it also works while a sequence runs"); playing = false; m.run(60);
        m.tap(Card + 9); m.run(30); check(lit().empty() && m.text(PadMore) == "Pick one on VIDEOS", "an empty pad has none"); tapRow(m, "clip 2"); check(cardName(m, "A1") == "clip 2" && m.text(PadPlace) == "A10 A1", "until you tap one");
        m.set(Scroll, 0); m.run(100); check(m.text(Page) == "3 to 10 of 10" && row(m, "clip 1") < 0, "(scrolled away)"); pad(41); m.run(100); check(row(m, "clip 1") >= 0 && lit() == "clip 1;", "selecting a pad scrolls to its video");
        pad(45); m.tap(Clear); m.run(60); pad(40); m.tap(Undo); m.run(60); m.tap(Undo); m.run(60); m.tap(Undo); m.run(60); check(cardName(m, "E1") == "clip 2", "Undo goes back through them");
        pad(40); m.tap(Clear); m.run(30);
        for (int c : { 5, 4 }) { if (m.get(Card + c) < .5f) { m.tap(Card + c); m.run(30); } m.tap(Clear); m.run(60); }
        pad(46); m.set(Start, 0); m.run(400);
        m.tap(Reset); m.run(30); check(m.get(FlipX) == 1 && m.text(Status) == "Tap again to reset it", "Reset asks first");
        m.tap(Reset); m.run(60); check(m.get(FlipX) == 0, "and resets");

        // the dice on PLAY and on LOOK: everything on that page at once, and nothing on the other
        none(m); m.tap(RandomPlay); m.run(60); check(m.text(Status) == "Hit a pad first", "the dice wants a pad");
        m.tap(Card + 4); m.run(30); m.tap(RandomLook); m.run(60); check(m.text(Status) == "Nothing on that pad yet", "and something on it");
        pad(46); m.run(400);
        const auto num = [&](int p) { return std::atoi(m.text(p).c_str()); };   // "250%" and "-90 degrees" both start with the number
        const auto look = [&] { return m.text(Zoom) + m.text(Hue) + m.text(Color) + m.text(Dark) + std::to_string(m.get(FlipX) + 2 * m.get(FlipY) + 4 * m.get(Invert) + 8 * m.get(Fit)); };
        const auto play = [&] { return m.text(Speed) + m.text(Loops) + m.text(Start) + m.text(Stop) + m.text(Way) + std::to_string(m.get(Style)); };
        const std::string wasLook = look(), wasPlay = play();
        std::set<std::string> plays, looks; bool room = true;
        for (int i = 0; i < 12; ++i)
        {
            m.tap(RandomPlay); m.run(60); plays.insert(play());
            room &= num(Speed) >= 50 && num(Speed) <= 200 && look() == wasLook;
        }
        check(plays.size() > 3, "the dice on PLAY rolls something different nearly every time");
        check(room, "within half speed and double, and LOOK is left alone");
        check(m.text(Status) == "Random settings. Undo on PADS", "and it says where to undo it");
        const std::string rolled = play();
        for (int i = 0; i < 12; ++i)
        {
            m.tap(RandomLook); m.run(60); looks.insert(look());
            room &= num(Zoom) >= 100 && num(Zoom) <= 250 && num(Color) <= 200 && num(Dark) <= 100 && std::abs(num(Hue)) <= 180;
        }
        check(looks.size() > 3, "and the dice on LOOK");
        check(room && play() == rolled, "within its own ranges, leaving PLAY alone");
        for (int i = 0; i < 24; ++i) { m.tap(Undo); m.run(30); }
        check(play() == wasPlay && look() == wasLook, "and Undo takes every roll back");
        m.run(1500);

        // moving start or stop while videos play: that picture shows, and then they come back
        for (int n : { 46, 47 }) { pad(n); m.set(Style, 1 / 3.f); m.run(60); }
        m.block(47); m.run(100); m.block(46); m.run(200); check(where() == whole, "two loops");
        m.set(Start, .5f); m.run(150); check(where() == "78 32 240 384" && m.text(Start) == "0:00.50", "moving Start shows that picture, even while the pad plays");
        m.run(1700); check(where() == whole, "then it plays again");
        m.block(46); m.run(150); m.block(47); m.run(150); check(where() == whole, "hitting them again starts them over"); m.allOff(); m.run(150); check(!covered(), "and STOP stops both");
        m.block(46); m.run(150); m.set(Start, 0); m.run(150); m.block(46); m.run(150); check(where() == whole, "a hit on the pad you're changing plays it"); m.run(1500); check(where() == whole, "and it keeps playing"); m.allOff(); m.run(150); check(!covered(), "until STOP");
        m.block(46); m.run(150); playing = true; m.run(20); m.set(Start, .25f); m.run(150); check(where() == whole, "while a sequence runs, the show goes on"); playing = false; m.run(150);
        for (int n : { 47, 46 }) { pad(n); m.set(Start, 0); m.run(30); m.set(Style, 0); m.run(60); } m.run(1500);

        // play styles and changes while it plays
        m.set(Style, 1 / 3.f); m.run(60); m.block(46); m.run(1400); check(where() == whole, "Loop goes round");
        playing = true; m.run(20); m.allOff(); m.run(100); check(covered(), "while a sequence runs, only STOP stops it");
        playing = false; m.run(150); m.block(46); m.run(150); m.allOff(); m.run(100); check(!covered(), "STOP with nothing running stops every video");
        m.block(46); m.run(150); check(covered(), "(playing again)"); m.call(effMainsChanged, 0); m.call(effMainsChanged, 1); m.run(100); check(!covered(), "also when the MPC only restarts its plugins, as a Live II does");
        beat = 7; m.run(30); m.block(46); m.run(150); check(covered(), "(playing again)"); beat = 0; m.run(100); check(!covered(), "or when the song goes back to the start");
        playing = true; m.run(20); m.block(46); m.run(100); beat = 3; m.run(20); beat = 0; m.run(100); check(covered(), "a sequence going round doesn't"); playing = false; m.run(100);
        m.block(46); m.run(100);
        m.set(Invert, 1); m.run(100); check(where() == whole, "settings change while it plays, without shrinking it");
        m.set(Speed, 1); m.run(100); check(m.text(Speed) == "400%" && where() == whole, "speed too");
        m.block(46); m.run(150); check(where() == whole, "the same pad starts a loop over"); m.allOff(); m.run(150); check(!covered(), "(stopped)");
        m.set(Style, 2 / 3.f); m.run(60); m.block(46); m.run(800); check(covered(), "Freeze keeps the last picture");
        m.block(47); m.run(1300); check(covered(), "and is still there when another pad has come and gone");
        m.block(46); m.run(150); check(!covered(), "until its own pad is hit again");
        m.block(47); m.run(30); m.set(Style, 1); m.run(30); m.block(47); m.run(1300); check(covered(), "While held keeps going");
        m.off(47); m.run(100); check(!covered(), "until you let go");
        m.block(47); m.off(47); m.run(200); check(!covered(), "even right away");
        m.block(47); m.run(200); m.tap(Clear); m.run(150); check(!covered() && card(m, "B1") < 0, "clearing a playing pad takes its video away");
        m.tap(ShowOff); m.run(30); pad(36); m.set(FlipY, 1); m.run(100); check(!covered(), "with Video off, nothing shows"); m.set(FlipY, 0); m.run(400);
        m.tap(ShowFull); m.run(30);
        std::printf("      slowest audio block %.0f us, of which %.0f its own work\n", m.worst, m.work);
    }
}

static std::string newest()   // the picture saved after the last hit
{
    char b[512] = "";
    FILE* p = popen(("ls -t '" + std::string(std::getenv("MPCTUBE_DRY")) + "'/hit-* | sed -n 1p").c_str(), "r");
    if (!fgets(b, sizeof b, p)) b[0] = 0;
    pclose(p);
    std::string s = b; if (!s.empty()) s.pop_back();
    return s;
}
static void expect(const char* filter)   // what ffmpeg has to do to the base picture to get the same. test.sh compares them
{
    if (FILE* f = fopen((std::string(std::getenv("MPCTUBE_DRY")) + "/expected").c_str(), "a")) { fprintf(f, "%s|%s\n", newest().c_str(), filter); fclose(f); }
}
#define BOX "drawbox=x=400:y=200:w=480:h=400:color=white:t=fill"
#define PLAIN(c) "drawbox=color=" c ":t=fill:w=iw:h=ih," BOX
static void layers(void* lib)   // two videos at once. test.sh compares the pictures: base has a test picture, key is a white box on green
{
    std::vector<uint8_t> saved;
    {
        Mpc m(lib);
        m.until("Ready. Hit a pad", 30000);
        m.tap(Change); m.run(60); tapRow(m, "STICK"); m.tap(Use); m.run(100);
        wait(m, 3000, [&] { return m.kind(row(m, "base")) == Film && m.kind(row(m, "key")) == Film; });
        auto on = [&](const char* video, std::initializer_list<int> pads) { freeRow(m, video); for (int n : pads) { m.block(n); m.run(20); } freeRow(m, video); m.run(60); };
        on("base", { 36, 37 }); on("key", { 38, 39, 40, 41 });
        check(ready(m, "C1") && ready(m, "D1"), "ready");
        auto stop = [&] { playing = true; m.run(10); playing = false; m.run(60); };
        auto pad = [&](int n) { m.block(n); m.run(60); stop(); };   // select it, then STOP
        auto settled = [&] { m.run(1500); };                       // the picture in the corner is gone
        const float loop = 1 / 3.f, freeze = 2 / 3.f, green = 1 / 5.f, luma = 1;
        for (int n : { 36, 37 }) { pad(n); m.set(Stop, 0); m.run(30); m.set(Style, freeze); m.run(400); }   // its first picture, for as long as we like
        for (int n : { 38, 39, 40, 41 }) { pad(n); m.set(Key, green); m.set(Style, loop); m.run(400); }
        pad(38); m.set(Behind, 0); m.run(400);              // black: the checks below put it over a plain backdrop, and a pad starts on the MPC's own screen
        check(m.text(Layer) == "Auto" && m.text(Group) == "Off" && m.text(Amount) == "40%", "the LAYER page shows the pad's settings");
        pad(39); m.set(Behind, 1); m.run(400);              // the MPC's own screen
        pad(40); m.set(Behind, 2 / 3.f); m.run(400);        // pink
        pad(37); m.tap(Step + 1); m.run(60); check(m.text(Layer) == "1", "plus on Layer"); m.tap(Step); m.run(60); check(m.text(Layer) == "Auto", "and minus");
        m.set(Layer, 9 / 9.f); m.run(400); check(m.text(Layer) == "9", "layer 9");
        settled();

        m.block(36); m.run(150); m.block(38); m.run(200);   // hits 1 and 2 of the real test
        check(covered(), "a keyed video over another"); expect(BOX);
        m.block(38); m.run(200); check(covered() && newest().find("note-38") != std::string::npos, "hitting the top one again starts it over"); expect(BOX);   // on top of the same one
        m.block(36); m.run(200); check(covered(), "stopping the one below leaves the top one"); stop(); check(!covered(), "STOP takes that away too");
        m.block(38); m.run(150); expect(PLAIN("black")); m.block(37); m.run(200); expect("null");   // 37 is on layer 9, so it hides 38
        m.block(41); m.run(200); check(newest().find("note-37") != std::string::npos, "a hit under a covering layer stays out of sight");   // and 38 made room for it
        m.block(37); m.run(200); check(covered(), "the one below was still there");
        m.block(36); m.run(200);                            // same layer: the newest is on top, and it covers everything
        expect("null"); stop(); check(!covered(), "STOP stops both");
        pad(41); m.set(Layer, 1); m.run(400); pad(36); m.set(Layer, 1 / 9.f); m.run(400); settled();
        m.block(41); m.run(150); m.block(36); m.run(200); expect(BOX); check(newest().find("note-36") != std::string::npos, "a hit on a lower layer goes underneath"); stop();
        pad(41); m.set(Layer, 0); m.set(Style, freeze); m.run(400); pad(36); m.set(Layer, 0); m.run(400); settled();

        m.block(40); m.run(200); expect("scale=1280:800:out_color_matrix=bt601:out_range=tv," PLAIN("0xff1f8f")); check(covered(), "one alone, over pink"); stop();
        m.block(39); m.run(200); check(covered(), "one alone, over the MPC's screen");
        {
            const std::string f = newest(); uint8_t corner[4] = { 9, 9, 9, 9 }, middle[4] = {};
            FILE* p = fopen(f.c_str(), "rb");
            if (p) { fseek(p, (100 * 800 + 100) * 4, SEEK_SET); fread(corner, 1, 4, p); fseek(p, (640 * 800 + 400) * 4, SEEK_SET); fread(middle, 1, 4, p); fclose(p); }
            check(f.find(".argb") != std::string::npos && corner[3] == 0 && corner[0] + corner[1] + corner[2] == 0 && middle[3] == 255 && middle[0] > 230 && middle[1] > 230 && middle[2] > 230, "the green is see-through, the box is solid");
        }
        m.block(36); m.run(150); m.block(41); m.run(150); expect(BOX);   // a third: 39 was the oldest
        m.block(41); m.run(100); m.block(36); m.run(200); check(!covered(), "a third video replaced the oldest");   // both freeze, so a second hit stops them

        pad(36); m.set(Group, 1 / 32.f); m.run(400); pad(38); m.set(Group, 1 / 32.f); m.run(400); check(m.text(Group) == "1", "mute group 1");
        settled();
        m.block(36); m.run(150); m.block(38); m.run(150); expect(PLAIN("black")); m.block(36); m.run(200); expect("null"); m.block(36); m.run(200); check(!covered(), "pads in one mute group cut each other off");
        m.block(36); m.run(150); m.block(41); m.run(150); m.block(41); m.run(200); check(covered(), "but not pads outside it"); stop();

        // the luma key. The box is white, the green around it about half as bright. 36 is in the same mute group as 38, so 41 goes over it
        pad(41); m.set(Key, luma); m.run(400); check(m.text(Low) == "20%" && m.text(High) == "100%" && m.text(Soft) == "20%", "Luma starts by dropping the dark parts");
        const auto range = [&](float low, float high) { pad(41); m.set(Low, low); m.set(High, high); m.run(400); settled(); m.block(36); m.run(150); m.block(41); m.run(200); };
        range(.2f, 1); expect("scale=1280:800:out_color_matrix=bt601:out_range=tv,drawbox=color=0x10d030:t=fill:w=iw:h=ih," BOX); stop();   // both are bright enough to stay
        range(.8f, 1); expect(BOX); stop();                       // only the box
        range(.6f, .4f); expect(BOX); stop();                     // ends crossed: the middle goes, and the green with it
#define GREEN(x, y, w, h) ",drawbox=x=" x ":y=" y ":w=" w ":h=" h ":color=0x10d030:t=fill"
        range(0, .7f); expect("scale=1280:800:out_color_matrix=bt601:out_range=tv" GREEN("0", "0", "1280", "200") GREEN("0", "600", "1280", "200") GREEN("0", "200", "400", "400") GREEN("880", "200", "400", "400")); stop();   // only the green
        pad(41); m.tap(StepMore); m.run(60); m.tap(StepMore + 1); m.tap(StepMore + 3); m.run(60); check(m.text(Low) == "5%" && m.text(High) == "75%", "minus and plus on both ends");
        std::vector<uint8_t> lit = save(m); { Mpc again(lib); load(again, lit); again.run(100); check(std::lround(again.get(Key) * 5) == 5 && again.text(Low) == "5%" && again.text(High) == "75%", "the project remembers the range"); }
        m.set(Key, green); m.run(400); settled();

        m.tap(ShowPreview); m.run(60); m.block(36); m.run(100); m.block(41); m.run(150); check(where() == "78 32 240 384", "two videos in the corner"); stop(); m.tap(ShowFull); m.run(60);
        /* Two pads struck in the same block, the way a sequence fires two at one tick. Both play: the stage used to
         * take only the newest hit out of a pass of its loop, which is right for a fast cut and wrong for a chord. */
        stop(); m.run(300);
        m.block(36, false, false, 41); m.run(400);
        /* BOX is the keyed box over the base picture, so this only holds if the pad struck first is still there. The
         * slower video has to be the one struck last: the picture is saved the moment the last hit first paints, and
         * a keyed video takes about ten milliseconds to get its first frame out. */
        check(covered(), "two pads struck in the same block both play"); expect(BOX);
        stop(); m.run(200);
        pad(38); saved = save(m);
        std::printf("      slowest audio block %.0f us, of which %.0f its own work\n", m.worst, m.work);
    }
    Mpc m(lib);
    load(m, saved); m.run(100);
    check(m.text(Group) == "1" && m.text(Layer) == "Auto" && std::lround(m.get(Key) * 5) == 1, "the project remembers");
}

static void click(Mpc& m, int n) { for (int i = 0; i < std::abs(n); ++i) { m.set(Turn, m.get(Turn) + (n < 0 ? -.01f : .01f)); m.run(12); } m.run(60); }   // the wheel, a click at a time: a hundredth on top of what the MPC last read
static void push(Mpc& m) { m.tap(Press); m.run(100); }   // and its push, which flips List Press
// The same wheel, once the selected pad at the top right has the focus. Which component the MPC gives the wheel to is
// the MPC's business and there is none of that here, so this sets the parameter the way a focused pad would.
static void padClick(Mpc& m, int n) { for (int i = 0; i < std::abs(n); ++i) { m.set(PadTurn, m.get(PadTurn) + (n < 0 ? -.01f : .01f)); m.run(12); } m.run(60); }
static int pointer(Mpc& m) { return (int)std::lround(m.get(Pointer) * 10); }   // 0 nothing, 1 to 8 a row, then the buttons
static std::string pointed(Mpc& m) { const int p = pointer(m); return p == 0 ? "nothing" : p == 9 ? "upper" : p == 10 ? "lower" : m.text(RowName + p - 1); }
static int listAt(Mpc& m) { return (int)std::lround(m.get(ListAt) * 3); }   // 0 videos, 1 drives, 2 a folder, 3 videos while Download from YouTube is open
static void wheel(void* lib)   // the whole way from no folder to a video on a pad, with only the wheel
{
    std::vector<uint8_t> saved;
    {
        Mpc m(lib);
        m.until("Ready. Hit a pad", 30000);
        check(pointer(m) == 0 && listAt(m) == 0, "no pointer until the wheel turns");
        click(m, 1); check(pointed(m) == "upper", "with no folder yet, it starts on Change folder");
        click(m, -3); check(pointed(m) == "upper", "and stops there");
        click(m, 1); check(pointed(m) == "lower", "Download from YouTube is below it"); push(m); check(listAt(m) == 0 && m.text(Status) == "Pick a folder first", "which needs a folder"); click(m, -1); m.run(2600);
        push(m); check(listAt(m) == 1 && pointed(m) == "CARD", "a push opens the drives, pointing at the first");
        click(m, 1); check(pointed(m) == "STICK", "one click, one down");
        click(m, 5); check(pointed(m) == "STICK", "the last one is the end");
        click(m, -2); check(pointed(m) == "upper", "Cancel is above the drives");
        push(m); check(listAt(m) == 0 && pointed(m) == "upper", "a push on it cancels");
        push(m); push(m); check(listAt(m) == 2 && m.text(Where) == "CARD" && pointed(m) == "Empty", "a push on a drive opens it, pointing at its first folder");
        click(m, 1); push(m); check(m.text(Where) == "Videos" && pointed(m) == "More", "and so on into the next");
        click(m, -1); check(pointed(m) == "Up one folder", "above it is Up one folder");
        push(m); check(m.text(Where) == "CARD" && pointed(m) == "Videos", "which points at the folder you came from");
        push(m); push(m); check(m.text(Where) == "More" && pointed(m) == "upper", "a folder with only videos points at Use this folder");
        click(m, 1); check(pointed(m) == "lower", "then Cancel"); click(m, 1); push(m); check(m.text(Where) == "Videos" && pointed(m) == "More", "then the list");
        click(m, 3); const std::string dim = pointed(m); push(m); check(listAt(m) == 2 && m.text(Where) == "Videos" && pointed(m) == dim, "a push on a video does nothing here");
        click(m, -30); check(pointed(m) == "upper", "a long turn up ends on Use this folder");
        push(m); check(listAt(m) == 0 && m.text(Where) == "Videos" && pointer(m) == 1, "and a push uses it, pointing at the first video");

        // the videos
        wait(m, 3000, [&] { return m.kind(row(m, "clip 1")) == Film; });
        for (int i = 0; i < 12 && pointed(m) != "clip 1"; ++i) click(m, 1);
        push(m); check(m.text(Status) == "Now hit a pad to put it on" && m.get(Row + row(m, "clip 1")) == 1, "a push picks a video");
        m.block(36); m.run(40); check(m.text(Status) == "On A01. More? Hit empty pads" && pointed(m) == "clip 1", "and pads take it");
        check(m.get(Row + row(m, "clip 1")) == 1, "which shows as the pad's video"); push(m); none(m); check(m.get(Row + row(m, "clip 1")) == 0, "another push lets it go");
        click(m, 20); check(m.text(Page) == "3 to 10 of 10" && pointer(m) == 8 && m.get(Scroll) < .01f, "turning past the last row scrolls the list, and the slider goes along");
        const std::string last = pointed(m); click(m, -8); check(m.text(Page) == "2 to 9 of 10" && pointer(m) == 1 && pointed(m) != last, "and back up");
        click(m, -30); check(pointed(m) == "upper" && m.text(Page) == "1 to 8 of 10", "all the way to Change folder");
        for (int i = 0; i < 3; ++i) m.set(Turn, m.get(Turn) + .01f);   // three clicks before the plugin gets to look
        m.run(60); check(pointer(m) == 2, "a fast turn counts every click");   // Download from YouTube, then two rows
        for (int i = 0; i < 200; ++i) { m.set(Turn, m.get(Turn) + (i / 25 % 2 ? -.02f : .02f)); m.block(); }
        m.run(400); check(m.get(Turn) == .5f, "and the wheel never runs out of room");

        // a finger takes over, and the wheel goes on from there
        touch(m, 4.4); m.run(400); check(pointer(m) == 0 && m.get(Row + 4) == 1, "a tap hides the pointer");
        click(m, 1); check(pointer(m) == 5, "which comes back on the row you tapped");
        touch(m, 4.4); m.run(400);
        m.set(Scroll, 0); m.run(60); m.set(Scroll, 1); m.run(60); check(pointer(m) == 0, "the slider hides it too");
        push(m); check(pointer(m) > 0 && m.get(Row + 4) == 0, "with nothing pointed at, a push only shows where it is");

        // the card on PLAY, LOOK and LAYER
        m.block(36); m.run(60);
        check(m.text(PadPlace) == "A01 C1" && spot(m) == 1 && m.text(PadName) == "clip 1" && m.text(PadMore) == " ", "every page shows the selected pad and its place, and the card its video");
        m.block(36 + 16 + 6); m.run(60); check(m.text(PadPlace) == "B07 A#2" && spot(m) == 7, "in any bank"); m.block(36); m.run(60);
        check(ready(m, "C1") && wait(m, 1000, [&] { return m.text(PadInfo) == "0:01"; }), "and how long its video is");
        m.tap(Clear); m.run(60); check(m.text(PadPlace) == "A01 C1" && spot(m) == 1 && m.text(PadName) == "Nothing on it yet." && m.text(PadInfo) == " ", "or that it's empty");
        freeRow(m, "clip 1"); m.block(36); m.block(37); m.run(60); tapRow(m, "clip 1");
        click(m, 1); check(pointer(m) > 0, "saved with the pointer showing"); saved = save(m);

        /* The wheel on the selected pad at the top right. It steps one pad at a time, over the empty ones as well: that
         * is how you reach a pad with nothing on it to give it a video, which is the thing it is most wanted for.
         * A01 and A02 have a video; this gives B05 one too, two banks along. */
        freeRow(m, "clip 2"); m.block(56); m.run(60); check(cardName(m, "G#2") == "clip 2", "a third pad, in bank B");
        m.block(36); m.run(60); check(m.text(PadPlace) == "A01 C1", "the first pad is selected");
        padClick(m, 1); check(m.text(PadPlace) == "A02 C#1" && spot(m) == 2, "a click moves to the next pad");
        padClick(m, 1); check(m.text(PadPlace) == "A03 D1" && spot(m) == 3 && card(m, "D1") < 0, "and on to an empty one, which is the point of it");
        padClick(m, 18); check(m.text(PadPlace) == "B05 G#2" && m.text(CardsPage) == "Bank B" && spot(m) == 5, "eighteen more reach bank B, and the page turns with it");
        padClick(m, 110); check(m.text(CardsPage) == "Bank H" && m.text(PadPlace).rfind("H16", 0) == 0, "a long turn ends on the very last pad");
        const std::string far = m.text(PadPlace);
        padClick(m, 1); check(m.text(PadPlace) == far, "the last one is the end");
        padClick(m, -127); check(m.text(PadPlace) == "A01 C1" && m.text(CardsPage) == "Bank A", "and back the other way, a pad to a click");
        padClick(m, -1); check(m.text(PadPlace) == "A01 C1", "the first one is the end too");
        m.tap(Clear); m.run(60); check(m.text(PadPlace) == "A01 C1" && card(m, "C1") < 0, "with A01 cleared it is empty and still selected");
        padClick(m, 1); check(m.text(PadPlace) == "A02 C#1", "and the wheel moves off it just the same");
        for (int i = 0; i < 3; ++i) m.set(PadTurn, m.get(PadTurn) + .01f);   // three clicks before the plugin gets to look
        m.run(60); check(m.text(PadPlace) == "A05 E1", "a fast turn counts every click");
        for (int i = 0; i < 200; ++i) { m.set(PadTurn, m.get(PadTurn) + (i / 25 % 2 ? -.02f : .02f)); m.block(); }
        m.run(400); check(m.get(PadTurn) == .5f, "and this wheel never runs out of room either");
        m.tap(Undo); m.run(60);   // A01 back, so the saved project above is still what the rest of this expects
        std::printf("      slowest audio block %.0f us, of which %.0f its own work\n", m.worst, m.work);
    }
    // a project from 0.5, with a second video on pad A1 after everything else
    const std::string t(saved.begin(), saved.end()); const size_t at = t.rfind("TUBE");
    const size_t pad = at + 4 + 2 + 2 + ((uint8_t)t[at + 6] | (size_t)(uint8_t)t[at + 7] << 8) + 2, how = (uint8_t)t[pad + 1] | (size_t)(uint8_t)t[pad + 2] << 8;
    const size_t path = pad + 3 + how, end = path + 2 + ((uint8_t)t[path] | (size_t)(uint8_t)t[path + 1] << 8);
    std::vector<uint8_t> five = saved;
    five.push_back(1); five.push_back(0); five.push_back(1); five.insert(five.end(), saved.begin() + (long)pad, saved.begin() + (long)end);
    const size_t n = five.size() - at; five[at - 4] = (uint8_t)n; five[at - 3] = (uint8_t)(n >> 8);
    Mpc m(lib);
    check(load(m, five), "a project from 0.5 opens"); m.run(100);
    check(pointer(m) == 0, "with no pointer, as the MPC hasn't given us the wheel yet"); check(m.text(PadPlace) == "A02 C#1" && spot(m) == 2 && cardName(m, "C1") == "clip 1" && cardName(m, "C#1") == "clip 1", "with the first video on each pad");
    check(m.until("Ready. Hit a pad", 10000) && ready(m, "C1"), "ready"); m.block(36); m.run(150); check(covered(), "it plays");
    check(ours(save(m)).size() == ours(saved).size(), "saving it again leaves the second one out");
    for (size_t cut = 0; cut < five.size(); cut += 11) { std::vector<uint8_t> part(five.begin(), five.begin() + (long)cut); load(m, part); }
    m.run(50); check(true, "survives damaged projects");
}

static void tries(void* lib)   // the play button on each pad of the PADS page
{
    const char *whole = "0 0 800 1280", *corner = "78 32 240 384";
    Mpc m(lib);
    m.until("Ready. Hit a pad", 30000);
    check(m.get(CardFilled) == 0, "a scene that waits for a pad has no play button");
    m.tap(Card + 8); m.run(30); check(m.text(PadPlace) == "A09 G#1", "an empty pad is selected"); m.tap(Card); m.run(30); check(m.text(PadPlace) == "No pad" && spot(m) == 0, "and a tap on a scene lets go of it, everywhere"); m.tap(Card); m.run(30);
    m.tap(Change); m.run(60); tapRow(m, "CARD"); tapRow(m, "Videos"); m.tap(Use); m.run(100);
    wait(m, 3000, [&] { return m.kind(row(m, "clip 1")) == Film; });
    freeRow(m, "clip 1"); for (int n : { 36, 37, 38, 52 }) { m.block(n); m.run(20); } freeRow(m, "clip 1");
    check(ready(m, "C1") && ready(m, "C#1") && ready(m, "D1") && ready(m, "E2"), "ready"); cell(m, "C1"); m.run(30);
    check(m.get(CardFilled) == 1 && m.get(CardFilled + 2) == 1 && m.get(CardFilled + 3) == 0, "pads with a video have one, empty ones don't");
    m.allOff(); m.run(100);
    auto lit = [&] { int n = 0, at = -1; for (int i = 0; i < 16; ++i) if (m.get(CardPlay + i) == 1) { ++n; at = i; } return n > 1 ? 99 : at; };

    m.tap(CardPlay + 1); m.run(12); check(lit() == 1, "its button lights up at once");
    m.run(150); check(where() == corner && lit() == 1, "the video plays in the corner, though Video is on Full");
    check(m.text(PadPlace) == "A02 C#1" && m.get(Card + 1) == 1, "and the pad is selected");
    m.run(1300); check(!covered() && lit() == -1, "a one-shot ends by itself, and the button goes out");
    m.tap(CardPlay + 1); m.run(250); m.tap(CardPlay + 1); m.run(150); check(!covered() && lit() == -1, "a second tap stops it");
    m.tap(CardPlay + 1); m.run(250); m.tap(CardPlay); m.run(150); check(where() == corner && lit() == 0, "another pad's button takes over");
    m.block(38); m.run(200); check(where() == whole && lit() == -1, "a hit plays for real, on the whole screen");
    m.tap(CardPlay); m.run(200); check(where() == corner && lit() == 0, "and the button takes over from that");
    m.run(1300); check(!covered(), "with nothing left behind");

    m.block(36); m.run(60); m.set(Style, 1.f / 3); m.run(1500); m.allOff(); m.run(100);
    m.tap(CardPlay); m.run(1800); check(where() == corner && lit() == 0, "a pad that loops goes round");
    m.off(36); m.run(60); check(covered(), "until you say so"); m.block(36); m.run(200);
    check(where() == whole && lit() == -1, "hitting that same pad plays it, and doesn't just stop it"); m.allOff(); m.run(100);
    m.set(Style, 1); m.run(400); m.tap(CardPlay); m.run(1800); check(where() == corner, "a pad that plays while held goes round too");
    m.block(36); m.off(36); m.run(200); check(!covered() && lit() == -1, "and lets go when it's really hit");
    m.set(Style, 1.f / 3); m.run(400); m.tap(CardPlay); m.run(200); m.tap(CardsNext); m.run(60);
    check(lit() == -1 && covered(), "on another bank no button is lit"); m.tap(CardPlay); m.run(200); check(lit() == 0 && where() == corner && m.text(PadPlace) == "B01 E2", "and its pads have their own");
    m.tap(CardsPrev); m.run(60); m.tap(CardPlay); m.run(200); check(lit() == 0, "back again");
    m.set(Start, .5f); m.run(200); check(covered(), "Start shows its picture"); m.run(1800); check(where() == corner && lit() == 0, "and then it goes on"); m.set(Start, 0); m.run(1900);
    m.allOff(); m.run(100); check(!covered() && lit() == -1, "STOP stops it");

    // the preview's window, on every page
    m.block(37); m.run(60); m.allOff(); m.run(60); m.tap(Try); m.run(150); check(where() == corner && lit() == 1 && m.get(Try) == 1, "the window plays the selected pad");
    m.tap(Try); m.run(150); check(!covered() && lit() == -1 && m.get(Try) == 0, "and a tap on it stops that");
    m.tap(CardPlay); m.run(150); check(m.get(Try) == 1, "it lights up with a pad's own button too"); m.tap(Try); m.run(150); check(!covered(), "and stops that one");
    m.tap(ShowPreview); m.run(60); m.block(36); m.run(150); check(where() == corner && m.get(Try) == 0, "with Video on Preview, a hit plays there");
    m.tap(Try); m.run(150); check(!covered() && m.get(Try) == 0, "and a tap stops it"); m.tap(ShowFull); m.run(60);
    none(m); m.tap(Try); m.run(60); check(!covered() && m.text(Status) == "Hit a pad first", "with no pad selected, it says so"); m.block(41); m.run(60); m.tap(Try); m.run(60); check(!covered() && m.get(Try) == 0 && m.text(Status) == "Nothing on that pad yet", "or that it's empty");

    m.tap(ShowOff); m.run(60); m.tap(CardPlay + 1); m.run(200); check(where() == corner, "it works with Video off");
    m.run(1200); check(!covered(), "and ends"); m.tap(ShowFull); m.run(60); m.tap(CardPlay); m.run(200); m.tap(ShowOff); m.run(150); check(!covered() && lit() == -1, "tapping Off stops it"); m.tap(ShowFull); m.run(60);

    playing = true; m.run(30); m.tap(CardPlay + 1); m.run(200); check(where() == corner, "while a sequence runs without videos, it plays");
    m.block(36); m.run(200); m.tap(CardPlay + 1); m.run(200); check(where() == whole && lit() == -1 && m.text(Status) == "Stop the sequence to preview", "with videos, the show goes on");
    playing = false; m.run(100); check(!covered(), "STOP");
    for (int i = 0; i < 40; ++i) { m.tap(CardPlay + i % 3); m.run(i % 7 * 6); } m.run(300); m.allOff(); m.run(150); check(!covered() && lit() == -1, "fast tapping leaves nothing behind");
    m.tap(CardPlay + 1); m.run(100); m.tap(Clear); m.run(200); check(!covered() && m.get(CardFilled + 1) == 0 && lit() == -1, "clearing the pad stops it, and takes its button away");
    m.tap(CardPlay); m.run(200); std::vector<uint8_t> s = save(m); m.allOff(); m.run(100); check(load(m, s), "saved while it played"); m.run(200); check(!covered() && lit() == -1, "it opens with nothing playing");
    std::printf("      slowest audio block %.0f us, of which %.0f its own work\n", m.worst, m.work);
}

static void loading(void* lib)   // a pad that's hit while its video is still being prepared shows how far that is. test.sh makes copying slow, and looks at the pictures
{
    Mpc m(lib);
    m.until("Ready. Hit a pad", 30000);
    m.tap(Change); m.run(60); tapRow(m, "CARD"); tapRow(m, "Videos"); m.tap(Use); m.run(100);
    wait(m, 3000, [&] { return m.kind(row(m, "clip 1")) == Film; });
    m.run(800);   // the loading pictures have a copy of their own to make first
    freeRow(m, "clip 1"); m.block(36); m.run(40); freeRow(m, "clip 1");
    check(wait(m, 8000, [&] { return m.text(CardMore + cell(m, "C1")).rfind("Loading", 0) == 0; }) && !covered(), "a new video says Loading on its pad");
    m.block(36);
    check(wait(m, 1000, [&] { return covered(); }), "a hit shows the loading picture");
    m.run(900); check(covered() && m.text(CardMore + cell(m, "C1")).rfind("Loading", 0) == 0, "for a moment, while it's still loading");
    check(wait(m, 1500, [&] { return !covered(); }), "then the MPC's screen is back");
    check(m.text(Stop).substr(0, 3) == "0:0" , "its length is known already"); m.set(Start, .5f); m.run(400); const std::string early = m.text(Start); check(early != "-" && early != "0:00.00", "so its start can be set");
    check(ready(m, "C1", 20000), "the copy gets made behind it"); m.run(400); check(m.text(Start) == early, "and stays set"); m.set(Start, 0); m.run(1800);
    m.run(300); m.block(36); m.run(200); check(covered(), "and then the pad plays its video");
    m.allOff(); m.run(100);
    // The loading picture never gets in a playing video's way. test.sh counts how often it was shown, and looks at the last picture
    freeRow(m, "clip 1"); m.block(37); m.run(40); freeRow(m, "clip 1");
    freeRow(m, "clip 3"); m.block(40); m.run(40); freeRow(m, "clip 3"); m.run(100);
    const auto loading = [&] { const std::string t = m.text(CardMore + cell(m, "E1")); return t == "Waiting" || t.rfind("Loading", 0) == 0; };
    check(ready(m, "C#1") && loading(), "one more pad plays, and another waits for its copy");
    m.allOff(); m.run(1200);
    m.block(36); m.run(60); m.block(37); m.run(60); m.block(40); m.run(200);
    check(covered() && loading(), "while videos play, a hit on the waiting pad leaves them be");
    m.allOff(); m.run(300);
    m.block(37, false, false, 40); m.run(200);
    check(covered() && loading(), "hit together with a pad that's ready, the ready one plays");
    std::printf("      slowest audio block %.0f us, of which %.0f its own work\n", m.worst, m.work);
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
    check(cardName(m, "C1") == "Night Drive" && cardName(m, "D1") == "Mirror Ball" && cardName(m, "F1") == "Tunnel" && m.text(CardMore + 1) == "Hit a pad" && m.text(CardName + 1) == "Levels", "with the same scenes on the same pads");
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

static void get(void* lib)   // Download from YouTube, with a pretend yt-dlp (test.sh makes it) and curl for a phone
{
    const char *whole = "0 0 800 1280", *corner = "78 32 240 384";
    enum { Get = 237, Address = 238 };
    const std::string here = std::getenv("MPCTUBE_DRY");
    auto phone = [&](const std::string& what, const std::string& body) { return system(("curl -s -m 5 -o /dev/null -f -d '" + body + "' 'http://" + what + "'").c_str()) == 0; };
    auto helpers = [] { return system("pgrep -f 'get/pretend-mark' >/dev/null") == 0; };
    std::vector<uint8_t> saved;
    {
        Mpc m(lib);
        m.until("Ready. Hit a pad", 30000);
        m.tap(Get); m.run(60); check(m.get(Get) == 0 && m.text(Status) == "Pick a folder first" && listAt(m) == 0, "Download from YouTube needs a folder");
        m.tap(Change); m.run(60); tapRow(m, "SCRATCH"); m.tap(Use); m.run(100); wait(m, 3000, [&] { return m.kind(row(m, "clip 1")) == Film; });
        tapRow(m, "clip 1"); m.block(37); m.run(60); check(ready(m, "C#1"), "ready"); m.run(2600);
        m.tap(Get); check(wait(m, 5000, [&] { return m.text(Address) != " "; }), "it opens"); m.run(200);
        const std::string at = m.text(Address);
        check(listAt(m) == 3 && at.size() <= 31 && where() == corner, "with a code in the preview's place, and the address on the page");
        check(row(m, "clip 1") >= 0 && pointer(m) == 0, "the list stays");
        // the code belongs to that view of the page: leave it and the code leaves the screen, so what was behind it is back
        m.tap(Change); m.run(250); check(listAt(m) != 3 && !covered(), "browsing takes the code off the screen");
        m.tap(Change); m.run(350); check(listAt(m) == 3 && where() == corner, "and coming back to the page puts it there again");
        // a pad goes first, while the code is still waiting for a phone
        m.block(37); m.run(200); check(where() == whole, "a hit takes the code's place");
        check(wait(m, 4000, [&] { return where() == corner; }), "and it comes back afterwards");
        m.tap(Try); m.run(250); check(where() == corner && m.get(Try) == 1, "a preview takes its place too"); m.tap(Try); m.run(200); check(where() == corner, "for a moment");

        check(!phone(at + "x/get", "youtu.be/good_______") && where() == corner, "a wrong address leaves the code where it is");
        check(!phone(at + "/get", "nothing") && phone(at + "/get", "https://youtu.be/slow_______?si=x"), "a phone sends a link");
        // the code has done its job the moment a phone has the page, so it comes off and what was behind it is back
        check(wait(m, 3000, [&] { return !covered(); }), "and then the code comes off the screen by itself");
        check(m.text(Address) != " " && listAt(m) == 3, "though the page stays open, so the phone can go on using it");
        check(wait(m, 3000, [&] { return m.text(Status).rfind("Downloading ", 0) == 0; }), "the page says how far it is"); std::string first = m.text(Status);
        check(phone(at + "/get", "youtu.be/fail_______") && phone(at + "/get", "youtu.be/good_______") && wait(m, 3000, [&] { return m.text(Status).find(". 2 more") != std::string::npos; }), "and how many wait"); check(m.text(Status) != first, "it counts");
        check(!covered(), "the code stays off");
        check(wait(m, 8000, [&] { return m.text(Status) == "Saved Slow one"; }), "it says when a video is there");
        check(wait(m, 8000, [&] { return m.text(Status) == "That video isn't available"; }), "or what went wrong");
        check(wait(m, 8000, [&] { return m.text(Status).rfind("Saved A very", 0) == 0; }) && m.text(Status).size() <= 31, "a long title is cut to fit"); std::printf("      %s\n", m.text(Status).c_str()); check(wait(m, 4000, [&] { return row(m, "A very long titl...s on the MPC") >= 0 && row(m, "Slow one") >= 0; }), "and they're in the list, without being asked");
        m.block(40); m.run(60); tapRow(m, "Slow one"); m.set(Style, 1.f / 3); m.run(400); check(cardName(m, "E1").rfind("Slow one", 0) == 0 && ready(m, "E1"), "a tap puts it on the selected pad"); m.allOff(); m.run(200); m.block(40); m.run(1500); check(where() == whole, "and it plays"); m.allOff(); m.run(200);

        // the wheel, and closing
        click(m, 1); click(m, -20); check(pointed(m) == "upper", "the wheel reaches Done"); push(m); check(wait(m, 3000, [&] { return listAt(m) == 0; }) && m.text(Address) == " ", "which closes it"); m.run(300);
        check(!covered() && !phone(at + "/get", "youtu.be/good_______"), "the code and the phone page are gone"); check(pointer(m) > 0, "the pointer is still there");
        // one more: links that are on their way get finished, and closing the project stops everything
        m.tap(Get); wait(m, 5000, [&] { return m.text(Address) != " "; }); m.run(100); const std::string two = m.text(Address); check(two != at, "opening it again makes a new address");
        phone(two + "/get", "youtu.be/forever____"); wait(m, 3000, [&] { return m.text(Status).rfind("Downloading ", 0) == 0; }); m.tap(Get); m.run(400); check(listAt(m) == 0 && !covered() && helpers(), "Done lets a download go on");
        m.tap(Get); m.run(400); check(listAt(m) == 3 && where() == corner, "and it can be opened again meanwhile"); saved = save(m);
        std::printf("      slowest audio block %.0f us, of which %.0f its own work\n", m.worst, m.work);
    }
    for (int i = 0; i < 100 && helpers(); ++i) usleep(20000);
    check(!helpers() && system(("ls -A '" + here + "/SCRATCH' | grep -q part").c_str()) != 0, "nothing is left running or half done");
    unlink((here + "/covered").c_str());   // the pretend screen outlives its program, a real one doesn't

    // Nothing can tell the plugin you looked away from the page, so a code nobody scans gives up by itself
    setenv("MPCTUBE_CODE_WAIT", "4000", 1);
    {
        Mpc w(lib); load(w, saved); w.until("Ready. Hit a pad", 8000); w.run(200);
        w.tap(Get); check(wait(w, 5000, [&] { return w.text(Address) != " "; }) && wait(w, 1500, [&] { return where() == corner; }), "the code waits for a phone");
        check(wait(w, 8000, [&] { return !covered(); }), "and gives up when none comes");
        check(w.text(Address) != " " && listAt(w) == 3, "the page is still open, so the address on it still works");
    }
    unsetenv("MPCTUBE_CODE_WAIT");
    unlink((here + "/covered").c_str());
    Mpc m(lib); load(m, saved); m.until("Ready. Hit a pad", 8000); m.run(200);
    check(listAt(m) == 0 && !covered() && m.text(Address) == " " && m.get(Get) == 0, "a project never opens with it on");
    m.tap(Get); if (!wait(m, 3000, [&] { return m.text(Address) != " "; })) std::printf("      %s, folder %s\n", m.text(Status).c_str(), m.text(Where).c_str()); m.run(100); check(system("pkill -9 -f '^mpctube-get .*/test/Content/'") == 0 && wait(m, 3000, [&] { return m.text(Status) == "The downloader stopped"; }) && listAt(m) == 0, "if the downloader fails, the page says so");
    m.block(40); m.run(200); check(where() == whole, "and the pads play on"); m.allOff(); m.run(100);
    m.tap(Get); check(wait(m, 5000, [&] { return m.text(Address) != " "; }), "and it can start again"); m.run(200); std::printf("address: %s\n", m.text(Address).c_str());   // test.sh reads the code
}

static void sounding(void* lib)   // a clip's own sound comes out, and what is on screen runs off that sound
{
    Mpc m(lib);
    m.until("Ready. Hit a pad", 30000);
    m.tap(Change); m.run(60); tapRow(m, "SCRATCH"); m.tap(Use); m.run(100);
    wait(m, 3000, [&] { return m.kind(row(m, "tone")) == Film && m.kind(row(m, "hush")) == Film; });
    freeRow(m, "tone"); m.block(36); m.run(20); freeRow(m, "tone");
    freeRow(m, "hush"); m.block(37); m.run(20); freeRow(m, "hush");
    check(ready(m, "C1") && ready(m, "C#1"), "ready");
    m.mayHear = true;   // from here on sound is the point

    m.loud = 0; m.block(37); m.run(500); check(m.loud == 0 && covered(), "a clip with no sound in it makes none");
    m.allOff(); m.run(200);
    m.loud = 0; m.block(36); m.run(500); check(m.loud > .02f, "a clip with sound in it is heard");
    m.run(700); m.loud = 0; m.run(400); check(m.loud == 0 && !covered(), "and goes quiet as it ends");

    /* How soon after the hit the first sample comes out. The ring is deep so a stall in the stage cannot empty it, and
     * that depth would be latency if a hit had to queue behind it -- so the stage writes a hit over the part of the ring
     * the plugin has not played yet instead. This is what holds it to that: the whole ring's depth is far past this bar,
     * so a ring made deeper again without the splice would fail here. Each block is 2.9 ms. */
    m.allOff(); m.run(400);
    m.loud = 0; m.block(36);
    int blocks = 0; while (m.loud == 0 && blocks < 60) { m.block(); ++blocks; }
    std::printf("      the first sound of a hit came %d blocks after it, about %d ms\n", blocks, blocks * 29 / 10);
    check(m.loud > 0 && blocks <= 12, "the sound of a hit starts straight away, not behind the whole ring");
    m.allOff(); m.run(300);

    /* The picture takes its time from the sound, not from the clock. Here each block is played over twice as much real
     * time as it holds, so a clip with sound lasts twice as long on the wall while a silent one keeps to the clock.
     * Both are given the same number of blocks: 200 of them is 580 ms of sound but about 1.7 s of waiting. */
    m.pace = 2;
    m.block(36); m.run(600); check(covered(), "a sounding clip waits for its sound");
    m.run(600); check(!covered(), "and ends when the sound runs out");
    m.allOff(); m.run(100);
    m.block(37); m.run(600); check(!covered(), "a silent one keeps to the clock");
    m.pace = 1; m.allOff(); m.run(200);

    // the two levels: the pad's own, and the one over all of them
    check(m.text(Sound) == "100%" && m.text(SoundAll) == "100%", "both start all the way up");
    m.block(36); m.run(40); m.allOff(); m.run(100);
    m.set(Style, 1.f / 3); m.run(200);   // Loop, so it is still going while the levels are moved about
    m.block(36); m.run(300); m.loud = 0; m.run(200); check(m.loud > .02f, "the tone is playing");
    m.set(Sound, 0); m.run(200); m.loud = 0; m.run(200);
    check(m.loud == 0 && covered() && m.text(Sound) == "Off", "this pad turned off is silent, and still on screen");
    m.set(Sound, 1); m.run(200); m.loud = 0; m.run(200); check(m.loud > .02f, "and comes back where it would have been");
    m.set(SoundAll, 0); m.run(200); m.loud = 0; m.run(200); check(m.loud == 0 && covered(), "all pads off is silent too");
    m.set(SoundAll, 1); m.run(200); m.loud = 0; m.run(200); check(m.loud > .02f, "and back");
    m.tap(SoundStep); m.run(60); check(m.text(Sound) == "95%", "a step down moves this pad by five");
    m.tap(SoundAllStep + 1); m.run(60); check(m.text(SoundAll) == "100%", "and the one over all of them stops at the top");
    m.allOff(); m.run(200); m.set(Style, 0); m.run(200);

    /* Tuning. Semi and Fine are Speed in a sampler's units, so each follows the other. The plugin writes the settled
     * values back three tenths of a second after the last move, so each change is given longer than that. */
    check(m.text(Semi) == "0" && m.text(Fine) == "0" && m.text(Speed) == "100%", "a pad starts as filmed");
    m.set(Semi, 1.f); m.run(500); check(m.text(Semi) == "+24" && m.text(Speed) == "400%", "the top of Semi is the top of Speed");
    m.set(Semi, 0.f); m.run(500); check(m.text(Semi) == "-24" && m.text(Speed) == "25%", "and the bottom is the bottom");
    m.set(Semi, 36.f / 48); m.run(500); check(m.text(Semi) == "+12" && m.text(Speed) == "200%", "an octave up is twice the speed");
    m.set(Fine, 1.f); m.run(500); check(m.text(Fine) == "+50" && m.text(Semi) == "+12", "half a semitone stays with its semitone");
    m.tap(FineStep); m.run(200); check(m.text(Fine) == "+45", "a step moves fine by five cents");
    m.tap(SemiStep + 1); m.run(200); check(m.text(Semi) == "+13" && m.text(Fine) == "+45", "and a step of Semi moves one semitone, leaving Fine alone");
    m.set(Speed, .5f); m.run(500);
    check(m.text(Speed) == "100%" && m.text(Semi) == "0" && m.text(Fine) == "0", "and Speed back in the middle is back in tune");
    m.set(Semi, 36.f / 48); m.run(500);

    // a one-shot an octave up takes half as long, picture and sound together
    m.loud = 0; m.block(36); m.run(300); check(m.loud > .02f && covered(), "an octave up still plays");
    m.run(300); check(!covered(), "and a one second clip is over in half a second");
    m.allOff(); m.run(100); m.set(Semi, .5f); m.run(200); check(m.text(Semi) == "0", "back in tune");

    /* Tuning while it plays does not start it over. A speed change gives the voice a new serial, and without care the
     * sound jumps back to the clip's start and drags the picture with it, because a sounding picture follows the sound.
     * The clip here is most of the way through when it is tuned right down: a moment left if it kept its place, and
     * four times the whole clip if it did not. */
    m.allOff(); m.run(200);
    /* Tuning while it plays does not start it over. A change of speed gives the voice a new serial, and the sound would
     * go back to the clip's start -- taking the picture with it, because a sounding picture follows the sound. This clip
     * is most of the way through when it is tuned right down, so it has a moment left if it kept its place and four
     * times the whole clip if it did not: it ends about 2.1 s after the hit either way, or about 4.2 s. */
    m.loud = 0; m.block(36); m.run(700); check(covered() && m.loud > .02f, "a clip is playing and sounding");
    m.set(Semi, 0.f); m.loud = 0; m.run(400);
    check(covered() && m.loud > .02f && m.text(Semi) == "-24", "tuned right down while it plays, it is still there and still heard");
    m.run(1800); check(!covered(), "and it ends where it had got to, not where it started");
    m.allOff(); m.run(100); m.set(Semi, .5f); m.run(300); check(m.text(Semi) == "0", "in tune again");

    /* Backwards and Bounce sound as well. A ready copy holds plain samples, so a voice running the other way is a step
     * of its own sign through the same file and nothing is decoded backwards. What has to hold is that the sound keeps
     * to the pictures: this clip is one second of them, so Backwards is over in a second like Forward, and Bounce goes
     * there and back and is still going at a second and a half. */
    m.block(36); m.run(40); m.allOff(); m.run(300);
    m.set(Way, .5f); m.run(400); check(m.text(Way) == "Backwards", "set to Backwards");
    m.loud = 0; m.block(36); m.run(400); check(covered() && m.loud > .02f, "a clip played Backwards is heard");
    m.run(900); m.loud = 0; m.run(400); check(m.loud == 0 && !covered(), "and is over when a forward one would be");
    m.allOff(); m.run(300);
    m.set(Way, 1.f); m.run(400); check(m.text(Way) == "Bounce", "set to Bounce");
    m.loud = 0; m.block(36); m.run(400); check(covered() && m.loud > .02f, "a clip set to Bounce is heard");
    m.run(900); m.loud = 0; m.run(300); check(covered() && m.loud > .02f, "and is still sounding where a forward one has ended");
    m.run(1100); m.loud = 0; m.run(400); check(m.loud == 0 && !covered(), "and ends once it is back where it started");
    m.allOff(); m.run(300);
    /* A bounce with a loop length turns round at the trim's end and goes back and forth over the piece, so its sound
     * has to turn round there too rather than running on past the end of the clip, where there is nothing to hear. */
    m.set(Style, 1.f / 3); m.run(60); m.set(Loops, 0); m.run(60); m.set(LoopLen, .5f); m.run(400);
    check(m.text(LoopLen) == "0:00.50" && m.text(Loops) == "Endless", "half of it, round and round");
    m.loud = 0; m.block(36); m.run(1300); check(covered() && m.loud > .02f, "a bounce over the piece is heard");
    m.loud = 0; m.run(1200); check(covered() && m.loud > .02f, "and stays heard while it goes round");
    m.allOff(); m.run(300); m.set(LoopLen, 1); m.run(60); m.set(Style, 0); m.run(400);
    m.set(Way, 0.f); m.run(400); m.loud = 0; m.block(36); m.run(400);
    check(covered() && m.loud > .02f, "and Forward is as it was");
    m.allOff(); m.run(300);

    // a project from before 0.8 has no Sound in it, and every pad comes up all the way
    m.set(Sound, .4f); m.run(200); check(m.text(Sound) == "40%", "turned down to 40");
    std::vector<uint8_t> saved = save(m);
    const size_t at = std::string(saved.begin(), saved.end()).rfind("TUBE");
    check(at != std::string::npos && saved[at + 4] == 5, "the project says version 5");
    saved[at + 4] = 2;   // what 0.7 wrote: those bytes of `how` were padding then, always 0
    { Mpc back(lib); load(back, saved); back.run(300); check(back.text(Sound) == "100%", "an older project comes up with its sound all the way up"); }

    // 0.8.0 saved Sound but no Tune, so the tuning has to be worked out from the percent again
    m.set(Speed, 1.f); m.run(500); check(m.text(Speed) == "400%" && m.text(Semi) == "+24", "Speed at the top");
    std::vector<uint8_t> old3 = save(m);
    {   // "TUBE", version, folder, then for each pad: note, the size of `how`, `how` itself, path. Tune is the last of `how`
        const size_t base = std::string(old3.begin(), old3.end()).rfind("TUBE");
        size_t at = base + 4;
        auto u16 = [&] { const size_t v = (size_t)old3[at] | (size_t)old3[at + 1] << 8; at += 2; return v; };
        u16(); old3[base + 4] = 3;
        at += u16();
        for (size_t pads = u16(), i = 0; i < pads; ++i)
        {
            ++at;
            const size_t size = u16();
            old3[at + size - 2] = old3[at + size - 1] = 0;   // what a project without Tune in it looks like
            at += size;
            at += u16();
        }
    }
    { Mpc back(lib); load(back, old3); back.run(300); check(back.text(Semi) == "+24" && back.text(Speed) == "400%", "an older project finds its tuning in its speed"); }
}

int main(int argc, char** argv)
{
    if (argc != 3) return 2;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    void* lib = dlopen(argv[1], RTLD_NOW);
    if (!lib) { std::printf("%s\n", dlerror()); return 2; }
    const std::string part = argv[2];
    if (part == "scenes") scenes(lib); else if (part == "screen") screen(lib); else if (part == "styles") styles(lib); else if (part == "folders") folders(lib); else if (part == "looks") looks(lib); else if (part == "layers") layers(lib); else if (part == "wheel") wheel(lib); else if (part == "tries") tries(lib); else if (part == "loops") loops(lib); else if (part == "loading") loading(lib); else if (part == "get") get(lib); else if (part == "sounding") sounding(lib); else if (part == "old") old(lib); else return 2;
    std::printf(bad ? "%d FAILED\n" : "all good\n", bad);
    return bad != 0;
}

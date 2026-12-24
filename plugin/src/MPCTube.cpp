// MPC Tube: hit a pad, get a picture.
//
// An instrument that makes no sound. Every note can have a video. It hands notes, pads and taps on the page to the stage, a
// separate program that finds, prepares and plays the videos (StageLink.h, ../player/src/stage.c).
//
// Who may touch what: the audio thread (process) owns the pads. The UI thread only copies them out to save a project, and
// leaves a loaded project in `staged_` for the audio thread to pick up.
#include "StageLink.h"
#include "FinalizeOnUnload.h"

namespace {

constexpr int kScenes = 4, kCards = 16;
enum
{
    kUnused,                   // the MPC flicks parameter 0 up and down on every load, so nothing lives here
    kVideo, kAfter,
    kNote0,                    // version 0.1 kept its four pads here. Only read, once, from old projects
    kAssign0 = kNote0 + kScenes,   // not used any more
    kForget = kAssign0 + kScenes,
    kStatus, kInfo,
    // new in 0.2. Ids and order are permanent, so new ones go at the end
    kRow0,                                 // the list on the VIDEOS page: a tap on a row
    kRowName0 = kRow0 + TUBE_ROWS,
    kRowLength0 = kRowName0 + TUBE_ROWS,
    kRowKind0 = kRowLength0 + TUBE_ROWS,
    kWhere = kRowKind0 + TUBE_ROWS, kPage, kBrowsing, kChange, kUp, kUse, kPrev, kNext,
    kCard0,                                // the pads in use on the PADS page: a tap selects one
    kCardNote0 = kCard0 + kCards,
    kCardName0 = kCardNote0 + kCards,
    kCardsPage = kCardName0 + kCards, kCardsPrev, kCardsNext, kClear,
    kPreview,                              // with Video on: in the corner instead of the whole screen
    kShow0,                                // the buttons Full, Preview and Off
    kScroll = kShow0 + 3, kScrolls,        // the slider next to the list, and whether there's anything to scroll
    kCardMore0,                            // the second line of a pad's name, or how its copy is doing
    kTouchX = kCardMore0 + kCards, kTouchY,   // a finger on the list
    kTitle,                                // the pad that PLAY and LOOK change
    kStart, kStop, kSpeed, kColor, kDark, kZoom, kPosX, kPosY, kStyle, kReverse, kFlipX, kFlipY, kInvert, kFit,   // its settings
    kNudge0,                               // a step down and a step up for each of the first six
    kCopy = kNudge0 + 12, kPaste, kReset, kCenter,
    kSetA1,                                // learns the note that pad A1 plays
    kLayer, kGroup, kAmount, kSoft, kKey, kBehind,   // more settings of the selected pad, on the LAYER page
    kStep0,                                // a step down and a step up for each of the first four
    kStepEnd = kStep0 + 7,
    kTake,                                 // which of the pad's videos PLAY, LOOK and LAYER change
    kPutAs,                                // on the VIDEOS page, for a pad that has a video: 0 the new one replaces it, 1 it's added. (In 0.5.0 and 0.5.1: which video it became, 0 to 3)
    kHits,                                 // which of its videos a hit plays: TUBE_MODE_...
    kRemove,                               // takes the selected video off its pad
    kVideos,                               // how many videos the selected pad has: the pages only show buttons for those
    kTakeName0,                            // their names, for the list on VIDEOS, PLAY, LOOK and LAYER
    kCount = kTakeName0 + TUBE_TAKES
};
constexpr int kEdits1 = kFit - kStart + 1, kEdits = kEdits1 + kBehind - kLayer + 1, kSliders1 = 6, kSliders = kSliders1 + 4;
constexpr int editAt(int e) { return e < kEdits1 ? kStart + e : kLayer + e - kEdits1; }      // the settings are in two stretches
constexpr int editOf(int i) { return i < kLayer ? i - kStart : kEdits1 + i - kLayer; }
constexpr uint32_t kKeys[5] = { 0, 0x10d030, 0x0030d8, 0x000000, 0xffffff };                 // Off, then between a screen on paper and one on film
constexpr uint32_t kBacks[3] = { 0x000000, 0xffffff, 0xff1f8f };                             // and then the MPC's own screen
const char* const kSceneNames[kScenes] = { "Night Drive", "Mirror Ball", "Levels", "Tunnel" };
const char kDemo[] = TUBE_DEMO "neon-night.mp4";
constexpr uint32_t kSceneMs = 2000;
constexpr int kBanks = 8;            // 8 banks of 16 pads are all 128 notes. They start at pad A1's note and go round
constexpr int kFirst = 36;           // C1: pad A1 of a drum program. Set A1 changes it
constexpr int kSpare = -2;           // on the PADS page: built-in scene 0 waiting for a pad, -3 is scene 1, and so on. -1 is an empty place
constexpr int kScrollTop = 10000;   // the slider's value with the list at its start: the MPC draws the highest value at the top

class MPCTube : public mpc::Plugin
{
public:
    MPCTube() : Plugin(makeInfo())
    {
        hidden(mpc::boolParam("unused", "Unused", false));
        addParam(mpc::boolParam("video", "Video", true));
        addParam(mpc::choiceParam("after", "Scene Ends", { "MPC screen", "Loop", "Hold" }, TUBE_AFTER_MPC));
        many(kScenes, "note", "Pad ", [](const char* id, const char* n) { return mpc::intParam(id, n, -1, 127, -1); });
        many(kScenes, "assign", "Set Pad ", button);
        hidden(button("forget", "Forget Pads"));
        hidden(text("status", "Status"));
        hidden(text("info", "Last Cut"));
        many(TUBE_ROWS, "row", "Row ", button);
        many(TUBE_ROWS, "rowname", "Row Name ", text);
        many(TUBE_ROWS, "rowlength", "Row Length ", text);
        many(TUBE_ROWS, "rowkind", "Row Kind ", [](const char* id, const char* n) { return mpc::choiceParam(id, n, { "Empty", "Dim", "Folder", "Video", "Up" }, 0); });
        hidden(text("where", "Folder"));
        hidden(text("page", "List Page"));
        hidden(button("browsing", "Browsing"));
        hidden(button("change", "Change Folder"));
        hidden(button("up", "Up"));
        hidden(button("use", "Use Folder"));
        hidden(button("prev", "List Back"));
        hidden(button("next", "List Next"));
        many(kCards, "card", "Card ", button);
        many(kCards, "cardnote", "Card Note ", text);
        many(kCards, "cardname", "Card Name ", text);
        hidden(text("cardspage", "Pads Page"));
        hidden(button("cardsprev", "Pads Back"));
        hidden(button("cardsnext", "Pads Next"));
        hidden(button("clear", "Clear Pad"));
        addParam(mpc::boolParam("preview", "Preview", false));
        hidden(button("showfull", "Show Full"));
        hidden(button("showpreview", "Show Preview"));
        hidden(button("showoff", "Show Off"));
        hidden(mpc::intParam("scroll", "Scroll", 0, kScrollTop, kScrollTop));
        hidden(button("scrolls", "Scrolls"));
        many(kCards, "cardmore", "Card More ", text);
        hidden(mpc::floatParam("touchx", "Touch X", 0, 1, 0));
        hidden(mpc::floatParam("touchy", "Touch Y", 0, 1, 0));
        hidden(text("title", "Pad Title"));
        hidden(mpc::floatParam("start", "Start", 0, 1, 0, "", 4));
        hidden(mpc::floatParam("stop", "Stop", 0, 1, 1, "", 4));
        hidden(mpc::logParam("speed", "Speed", 25, 400, 100, "", 0));   // 100% is in the middle
        hidden(mpc::intParam("color", "Color", 0, 200, 100));
        hidden(mpc::intParam("dark", "After Dark", 0, 100, 0));
        hidden(mpc::logParam("zoom", "Zoom", 100, 400, 100, "", 0));
        hidden(mpc::intParam("posx", "Position X", -100, 100, 0));
        hidden(mpc::intParam("posy", "Position Y", -100, 100, 0));
        hidden(mpc::choiceParam("style", "Play Style", { "One shot", "Loop", "Freeze", "While held" }, 0));
        hidden(button("reverse", "Reverse"));
        hidden(button("flipx", "Flip X"));
        hidden(button("flipy", "Flip Y"));
        hidden(button("invert", "Invert"));
        hidden(button("fit", "Fit"));
        many(2 * kSliders1, "nudge", "Nudge ", button);
        hidden(button("copy", "Copy"));
        hidden(button("paste", "Paste"));
        hidden(button("resetpad", "Reset Pad"));
        hidden(button("center", "Center"));
        hidden(button("seta1", "Set A1"));
        hidden(mpc::intParam("layer", "Layer", 0, 9, 0));
        hidden(mpc::intParam("group", "Mute Group", 0, 32, 0));
        hidden(mpc::intParam("keyamount", "Key Amount", 0, 100, 40));
        hidden(mpc::intParam("keysoft", "Key Softness", 0, 100, 20));
        hidden(mpc::choiceParam("key", "Key", { "Off", "Green", "Blue", "Black", "White" }, 0));
        hidden(mpc::choiceParam("behind", "Behind", { "Black", "White", "Pink", "MPC" }, 0));
        many(2 * (kSliders - kSliders1), "step", "Step ", button);
        hidden(mpc::choiceParam("take", "Video Number", { "1", "2", "3", "4" }, 0));
        hidden(mpc::choiceParam("putas", "Goes In As", { "1", "2", "3", "4" }, 0));
        hidden(mpc::choiceParam("hits", "Each Hit", { "Cycle", "Velocity", "Random" }, 0));
        hidden(button("remove", "Remove Video"));
        hidden(mpc::choiceParam("videos", "Videos", { "0", "1", "2", "3", "4" }, 0));
        many(TUBE_TAKES, "takename", "Video Name ", text);
        for (tube_pad& p : pads_) p = {};
        for (uint32_t& i : infoSeen_) i = 0;
        for (auto& c : cards_) c.store(-1, std::memory_order_relaxed);
        for (auto& c : counts_) c.store(0, std::memory_order_relaxed);
        rewind();
    }

    void prepare(double sampleRate, int) override
    {
        rate_ = (int)sampleRate;
        stage_.start();
        if (!told_ && stage_.linked()) { told_ = true; publish_ = true; }
    }
    void parameterChanged(int i, float) override { if (i == kTouchY) touches_.fetch_add(1, std::memory_order_relaxed); }   // any thread. Counted, so a tap on the same spot is a tap too
    void reset() override { fresh_.store(true, std::memory_order_release); }   // any thread: process() does the work

    void process(mpc::ProcessContext& ctx) override   // the framework has already filled the outputs with silence
    {
        stage_.playing();
        stage_.settings((uint32_t)mode(), getInt(kAfter));

        // STOP always gives the MPC's screen back.
        if (wasPlaying_ && !ctx.transport.playing) stage_.clear();
        if (wasPlaying_ != ctx.transport.playing) rewind();   // so a sequence plays the same videos every time
        // With nothing running there's no such change to see. But a Live II was seen restarting its plugins on every STOP,
        // and a second STOP sends the song back to the start.
        const bool fresh = fresh_.exchange(false, std::memory_order_acq_rel);
        const double beat = ctx.transport.ppqValid ? ctx.transport.ppqPos : 0;
        if (!wasPlaying_ && !ctx.transport.playing)
        {
            if (fresh) stage_.clear(2);
            else if (beat <= 0 && beat_ > 0) stage_.clear(3);
        }
        beat_ = beat;
        wasPlaying_ = ctx.transport.playing;

        if (fresh) settleIn();
        if (publish_) publishAll();
        followStage();
        readButtons();
        const bool listen = stage_.listening();
        if (listen && (heardFrames_ += ctx.numFrames) >= rate_ / 10) { heardFrames_ = 0; heard_ = 0; }
        for (int i = 0; i < ctx.numMidiEvents; ++i)
        {
            if (listen && heard_ < 16) { ++heard_; stage_.heard(ctx.midi[i].data); }   // 16 in a tenth of a second at most, so hits always get through
            if (ctx.midi[i].isNoteOn()) noteOn(ctx.midi[i].note(), ctx.midi[i].velocity());
            else if (ctx.midi[i].isAllNotesOff()) { if (!ctx.transport.playing) stage_.clear(1); }
            else if (ctx.midi[i].isNoteOff()) { if (has(ctx.midi[i].note())) stage_.off(ctx.midi[i].note()); }
        }
        readTouch(ctx.numFrames);
        readEdits(ctx.numFrames);
        putDown(ctx.numFrames);
        showCards();
        showStatus(ctx.numFrames);
    }

    // ----- the project ----------------------------------------------------------------------
    // "TUBE", version, folder, then for each pad: note, size of `how`, `how`, path. Then the selected pad's note plus 1, and pad A1's note.
    // Since 0.5 also the videos after the first on each pad: how many, then for each its number (1 to 3) and the same as above. Sizes in front, so a later version can
    // add settings and an older one can still read the rest.
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        tube_pad pad = {};
        std::vector<uint8_t> pads;
        char folder[TUBE_PATH];
        uint32_t n = 0, more = 0;
        size_t others = 0;
        // A project that was just loaded may not have reached the audio thread yet: save that one
        const bool waiting = stagedSeq_.load(std::memory_order_acquire) != takenSeq_.load(std::memory_order_acquire);
        copyOut(folder, waiting ? staged_->folder : folder_, sizeof folder, waiting);
        for (int slot = 0; slot < TUBE_SLOTS; ++slot)
        {
            if (slot == TUBE_NOTES) others = pads.size();
            copyOut(&pad, waiting ? &staged_->pads[slot] : &pads_[slot], sizeof pad, waiting);
            if (!pad.path[0]) continue;
            ++(slot < TUBE_NOTES ? n : more);
            if (slot >= TUBE_NOTES) pads.push_back((uint8_t)TUBE_TAKE(slot));
            pads.push_back((uint8_t)TUBE_NOTE(slot));
            put16(pads, sizeof pad.how);
            const uint8_t* h = reinterpret_cast<const uint8_t*>(&pad.how);
            pads.insert(pads.end(), h, h + sizeof pad.how);
            putText(pads, pad.path);
        }
        const char magic[4] = { 'T', 'U', 'B', 'E' };
        out.insert(out.end(), magic, magic + 4);
        put16(out, 2);
        putText(out, folder);
        put16(out, n);
        out.insert(out.end(), pads.begin(), pads.begin() + (long)others);
        int chosen = waiting ? staged_->selected : selectedShown_.load(std::memory_order_relaxed);
        if (chosen >= 0) chosen = TUBE_NOTE(chosen);
        out.push_back((uint8_t)(chosen >= -1 ? chosen + 1 : 255));   // 255: we don't know
        out.push_back((uint8_t)(waiting ? staged_->first : a01_.load(std::memory_order_relaxed)));
        put16(out, more);
        out.insert(out.end(), pads.begin() + (long)others, pads.end());
    }

    void loadExtraState(const uint8_t* d, size_t size) override
    {
        size_t at = 4;
        auto get16 = [&](uint32_t& v) { if (at + 2 > size) return false; v = (uint32_t)d[at] | (uint32_t)d[at + 1] << 8; at += 2; return true; };
        auto getText = [&](char (&to)[TUBE_PATH]) {
            uint32_t n = 0;
            if (!get16(n) || at + n > size || n >= TUBE_PATH) return false;
            std::memcpy(to, d + at, n); std::memset(to + n, 0, TUBE_PATH - n); at += n;
            return true;
        };
        std::unique_ptr<Project> p(new Project());
        uint32_t version = 0, n = 0;
        if (size < 4 || std::memcmp(d, "TUBE", 4) != 0 || !get16(version) || !getText(p->folder) || !get16(n)) return;
        auto getPad = [&](int take) {
            uint32_t howSize = 0;
            if (at >= size) return false;
            tube_pad& pad = p->pads[take * TUBE_NOTES + (d[at++] & 127)];
            pad.how = tube_how_plain();
            if (!get16(howSize) || at + howSize > size) return false;
            std::memcpy(&pad.how, d + at, std::min<size_t>(howSize, sizeof pad.how));
            at += howSize;
            if (!getText(pad.path)) return false;
            if (isDemo(pad) && pad.how.scene == 0) pad.how.scene = (uint8_t)(1 + (pad.how.in_ms / kSceneMs) % kScenes);   // before 0.3 the start said which scene it was
            return true;
        };
        for (uint32_t i = 0; i < n; ++i) if (!getPad(0)) return;
        if (at < size && d[at] <= TUBE_NOTES) p->selected = (int)d[at] - 1;
        if (at + 1 < size) p->first = d[at + 1] & 127;
        if (version == 1 && at < size)   // 0.3.1 and 0.3.2 had A01 an octave above the drum pads: keep the page, bring the notes down
        {
            int low = 0;
            while (low < TUBE_NOTES && !p->pads[low].path[0]) ++low;
            p->first = kFirst;
            if (low >= kFirst + 12)
            {
                std::rotate(p->pads, p->pads + 12, p->pads + TUBE_NOTES);
                if (p->selected >= 12) p->selected -= 12;
            }
        }
        at += 2;
        if (at < size)   // since 0.5: the other videos
        {
            if (!get16(n)) return;
            for (uint32_t i = 0; i < n; ++i)
            {
                if (at >= size) return;
                const int take = d[at++];
                if (take < 1 || take >= TUBE_TAKES || !getPad(take)) return;
            }
            for (int slot = TUBE_NOTES; slot < TUBE_SLOTS; ++slot) if (!p->pads[slot - TUBE_NOTES].path[0]) p->pads[slot].path[0] = 0;   // no gaps
        }
        // The audio thread may still be copying the previous one. It never waits, so we do, for a block or two at most.
        for (int i = 0; i < 200 && taking_.load(std::memory_order_acquire); ++i) usleep(500);
        if (!staged_) staged_.reset(new Project());
        stagedSeq_.fetch_add(1, std::memory_order_acq_rel);   // odd: hands off
        *staged_ = *p;
        stagedSeq_.fetch_add(1, std::memory_order_acq_rel);
    }

    // ----- words ----------------------------------------------------------------------------
    bool formatValue(int i, float plain, std::string& out) override   // 31 characters at most
    {
        if (i >= kNote0 && i < kNote0 + kScenes) { out = plain < 0 ? "No pad yet" : noteName((int)std::lround(plain)); return true; }
        if (i == kStatus) { out = statusText(statusShown_.load(std::memory_order_relaxed)); return true; }
        if (i == kInfo)
        {
            const int ms = infoShown_.load(std::memory_order_relaxed);
            out = ms > 0 ? "Last cut took " + std::to_string(ms) + " ms" : std::string(" ");
            return true;
        }
        if ((i >= kRowName0 && i < kRowKind0) || i == kPage)
        {
            out = " ";
            if (i == kPage)
            {
                uint32_t first = 0, total = 0;
                if (stage_.view(&tube_view::first, first) && stage_.view(&tube_view::total, total) && total > TUBE_ROWS) out = std::to_string(first + 1) + " to " + std::to_string(std::min(first + TUBE_ROWS, total)) + " of " + std::to_string(total);
                return true;
            }
            tube_row rows[TUBE_ROWS];
            if (!row(rows)) return true;
            const tube_row& r = rows[(i - kRowName0) % TUBE_ROWS];
            const char* s = i < kRowLength0 ? r.name : r.length;
            if (s[0]) out = s;
            return true;
        }
        if (i == kWhere) { out = " "; char w[64]; if (where(w) && w[0]) out = w; return true; }
        if ((i >= kCardNote0 && i < kCardsPage) || (i >= kCardMore0 && i < kCardMore0 + kCards))
        {
            const bool more = i >= kCardMore0;
            const int note = cards_[(i - (more ? kCardMore0 : kCardNote0)) % kCards].load(std::memory_order_relaxed);
            if (!more && i < kCardName0) out = place(noteAt(getInt(kCardsPage) % kBanks, i - kCardNote0));
            else if (note <= kSpare) out = more ? copyState(stage_.demo(), "Hit a pad") : kSceneNames[kSpare - note];
            else out = note < 0 ? std::string(" ") : more ? cardMore(note, counts_[i - kCardMore0].load(std::memory_order_relaxed)) : wrap(padName(note), false);
            return true;
        }
        if (i == kTitle)
        {
            const int note = selectedShown_.load(std::memory_order_relaxed);
            const int videos = videos_.load(std::memory_order_relaxed);
            if (note < 0) out = "Hit a pad to change it";
            else if (videos < 2) out = place(note) + "  " + shorten(padName(note), 21);
            else out = place(note).substr(0, 3) + " " + std::to_string(TUBE_TAKE(note) + 1) + "/" + std::to_string(videos) + "  " + shorten(padName(note), 21);
            return true;
        }
        if (i >= kTakeName0 && i < kTakeName0 + TUBE_TAKES)   // the page draws the numbers 1 to 4 itself
        {
            const int k = i - kTakeName0, slot = selectedShown_.load(std::memory_order_relaxed);
            if (slot < 0) out = k ? " " : "Hit a pad to see its videos";
            else if (k >= videos_.load(std::memory_order_relaxed)) out = "Empty";
            else out = shorten(padName(TUBE_NOTE(slot) + k * TUBE_NOTES), 27);
            return true;
        }
        if (i == kStart || i == kStop)
        {
            const uint32_t length = stage_.lengthMs(selectedShown_.load(std::memory_order_relaxed));
            char b[24] = "-";
            const long cs = std::lround((double)plain * length / 10);
            if (length) std::snprintf(b, sizeof b, "%ld:%02ld.%02ld", cs / 6000, cs / 100 % 60, cs % 100);
            out = b;
            return true;
        }
        if (i >= kSpeed && i <= kZoom) { out = std::to_string(std::lround(plain)) + "%"; return true; }
        if (i == kLayer || i == kGroup) { const long v = std::lround(plain); out = v ? std::to_string(v) : i == kLayer ? "Auto" : "Off"; return true; }
        if (i == kAmount || i == kSoft) { out = std::to_string(std::lround(plain)) + "%"; return true; }
        if (i == kCardsPage) { out = std::string("Bank ") + (char)('A' + std::max(0, (int)std::lround(plain)) % kBanks); return true; }
        return false;
    }

private:
    int heard_ = 0, heardFrames_ = 0;   // MIDI messages passed to the log lately
    struct Project { char folder[TUBE_PATH]; tube_pad pads[TUBE_SLOTS]; int selected /* -1 none, -2 the project doesn't say */, first /* pad A1's note */; Project() { std::memset(static_cast<void*>(this), 0, sizeof *this); selected = -2; first = kFirst; } };

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "MPC Tube";
        i.vendor = "Slow Ops";
        i.uniqueId = MPC_FOURCC('S', 'M', 't', 'b');
        i.version = 503;
        i.isInstrument = true;
        i.numInputs = 0;
        i.numOutputs = 2;
        return i;
    }
    static mpc::Param button(const char* id, const char* name) { return mpc::boolParam(id, name, false); }
    static mpc::Param text(const char* id, const char* name) { return mpc::intParam(id, name, 0, 99, 0); }   // the number means nothing: see nudge()
    void hidden(mpc::Param p) { p.automatable = false; addParam(p); }
    template <typename F> void many(int n, const char* id, const char* name, F make)
    {
        for (int i = 1; i <= n; ++i) hidden(make((id + std::to_string(i)).c_str(), (name + std::to_string(i)).c_str()));
    }
    static void put16(std::vector<uint8_t>& o, size_t v) { o.push_back((uint8_t)v); o.push_back((uint8_t)(v >> 8)); }
    static void putText(std::vector<uint8_t>& o, const char* s) { const size_t n = strnlen(s, TUBE_PATH - 1); put16(o, n); o.insert(o.end(), s, s + n); }

    // ----- parameters that are really buttons, lamps and words --------------------------------
    void put(int i, int plain)   // change a parameter of our own and tell the screen
    {
        if (getInt(i) == plain) return;
        set(i, (float)plain);
        notifyHostParameterChanged(i);
    }
    void nudge(int i) { set(i, (float)((getInt(i) + 1) % 100)); notifyHostParameterChanged(i); }   // the MPC reads its words again
    bool tapped(int i, bool lamp = false)   // the MPC flips it. We put it back to what the lamp should show
    {
        if (getBool(i) == lamp) return false;
        put(i, lamp);
        return true;
    }

    // ----- Video: Full, Preview or Off --------------------------------------------------------
    int mode() const { return !getBool(kVideo) ? TUBE_VIDEO_OFF : getBool(kPreview) ? TUBE_VIDEO_PREVIEW : TUBE_VIDEO_FULL; }
    void showMode()   // the three buttons follow the two settings, which a knob or automation can change too
    {
        static const int modes[3] = { TUBE_VIDEO_FULL, TUBE_VIDEO_PREVIEW, TUBE_VIDEO_OFF };
        for (int i = 0; i < 3; ++i)
            if (tapped(kShow0 + i, modeShown_ == modes[i]))
            {
                put(kVideo, modes[i] != TUBE_VIDEO_OFF);
                if (modes[i] != TUBE_VIDEO_OFF) put(kPreview, modes[i] == TUBE_VIDEO_PREVIEW);
            }
        if (modeShown_ == mode()) return;
        modeShown_ = mode();
        for (int i = 0; i < 3; ++i) put(kShow0 + i, modeShown_ == modes[i]);
    }

    // ----- pads (audio thread) ----------------------------------------------------------------
    // The UI thread copies them while we may be writing: a counter tells it to try again.
    void change(void* to, const void* from, size_t n) { tube_write(&seq_, to, from, (uint32_t)n); }
    void copyOut(void* to, const void* from, size_t n, bool still) const
    {
        for (int i = 0; i < 2000; ++i)
        {
            if (still) { std::memcpy(to, from, n); return; }
            if (tube_read(&seq_, to, from, (uint32_t)n, nullptr)) return;
            if (i > 100) usleep(100);
        }
    }
    // A pad has up to four videos, each in a slot: the note, plus 128 for each video before it. There are never gaps, so a
    // pad with a first video isn't empty, and a loop over TUBE_NOTES sees every pad.
    bool has(int slot) const { return pads_[slot].path[0] != 0; }
    int count(int note) const { int n = 0; while (n < TUBE_TAKES && has(note + n * TUBE_NOTES)) ++n; return n; }
    int selectedNote() const { return selected_ < 0 ? -1 : TUBE_NOTE(selected_); }
    void setMode(int note, int mode) { tube_pad p = pads_[note]; p.how.mode = (uint8_t)mode; setPad(note, p); }
    void clearPad(int note)
    {
        const tube_pad none = {};
        for (int slot = note + (TUBE_TAKES - 1) * TUBE_NOTES; slot >= 0; slot -= TUBE_NOTES) if (has(slot)) setPad(slot, none);
        added_[note] = false;
    }
    void removeVideo(int slot)   // the ones after it move up
    {
        const uint8_t mode = pads_[TUBE_NOTE(slot)].how.mode;
        added_[TUBE_NOTE(slot)] = false;
        for (; slot < TUBE_SLOTS && has(slot); slot += TUBE_NOTES)
        {
            tube_pad next = {};
            if (slot + TUBE_NOTES < TUBE_SLOTS) next = pads_[slot + TUBE_NOTES];
            setPad(slot, next);
        }
        if (has(TUBE_NOTE(slot))) setMode(TUBE_NOTE(slot), mode);
    }
    // ----- which video a hit plays -------------------------------------------------------------
    void rewind() { std::memset(next_, 0, sizeof next_); }   // Cycle starts at video 1 again
    uint32_t dice() { dice_ ^= dice_ << 13; dice_ ^= dice_ >> 17; return dice_ ^= dice_ << 5; }
    bool ready(int slot) const { const uint32_t s = stage_.info(slot) & 255u; return s == TUBE_PAD_READY || s == TUBE_PAD_NONE || s == TUBE_PAD_LOOKING; }
    int choose(int note, int velocity)   // a slot, or -1 if none of them can play yet
    {
        int can[TUBE_TAKES], n = 0;
        for (int slot = note; slot < TUBE_SLOTS && has(slot); slot += TUBE_NOTES) if (ready(slot)) can[n++] = slot;
        if (n < 2) return n ? can[0] : -1;
        int i = 0;
        switch (pads_[note].how.mode)
        {
            case TUBE_MODE_VELOCITY: i = std::min(n - 1, std::max(0, velocity - 1) * n / 127); break;
            case TUBE_MODE_RANDOM:
                i = (int)(dice() % (unsigned)n);
                if (n > 2 && can[i] == last_[note]) i = (i + 1 + (int)(dice() % (unsigned)(n - 1))) % n;   // not twice in a row. With two that would just be taking turns
                break;
            default: i = next_[note] % n; next_[note] = (uint8_t)((i + 1) % n);
        }
        last_[note] = (int16_t)can[i];
        return can[i];
    }
    int loadingSlot(int note) const   // one of the pad's videos that's still being prepared, the furthest along first. Or -1
    {
        int best = -1;
        uint32_t most = 0;
        for (int slot = note; slot < TUBE_SLOTS && has(slot); slot += TUBE_NOTES)
        {
            const uint32_t v = stage_.info(slot), s = v & 255u;
            if ((s == TUBE_PAD_COPYING || s == TUBE_PAD_QUEUED) && (best < 0 || v > most)) { best = slot; most = v; }
        }
        return best;
    }
    static bool isDemo(const tube_pad& p) { return std::strncmp(p.path, TUBE_DEMO, sizeof TUBE_DEMO - 1) == 0; }
    void setPad(int note, const tube_pad& p)   // note: or any other slot
    {
        settled_ = true;
        change(&pads_[note], &p, sizeof p);
        stage_.pad(note, p);
        sent_[note] = has(note);
        relist_ = true;
    }
    static int sceneOf(const tube_pad& p) { return p.how.scene ? (p.how.scene - 1) % kScenes : (int)(p.how.in_ms / kSceneMs) % kScenes; }
    static tube_pad demoPad(int scene)
    {
        tube_pad p = {};
        p.how = tube_how_plain();
        p.how.in_ms = (uint32_t)scene * kSceneMs;
        p.how.out_ms = p.how.in_ms + kSceneMs;
        p.how.scene = (uint8_t)(scene + 1);
        std::memcpy(p.path, kDemo, sizeof kDemo);
        return p;
    }
    void publishAll()
    {
        publish_ = false;
        for (int n = 0; n < TUBE_SLOTS; ++n)   // most pads have one video: don't write the empty places over and over
            if (n < TUBE_NOTES || has(n) || sent_[n]) stage_.pad(n, pads_[n]);
        for (int n = 0; n < TUBE_SLOTS; ++n) sent_[n] = has(n);
        stage_.folder(folder_);
    }

    void settleIn()   // after a load, and whenever the MPC restarts us
    {
        const uint32_t s = stagedSeq_.load(std::memory_order_acquire);
        if ((s & 1u) != 0) { fresh_.store(true, std::memory_order_release); return; }   // still being written: next block
        if (s != takenSeq_.load(std::memory_order_relaxed))
        {
            taking_.store(true, std::memory_order_release);
            if (stagedSeq_.load(std::memory_order_acquire) == s)
            {
                editing_ = false;
                change(pads_, staged_->pads, sizeof pads_);
                change(folder_, staged_->folder, sizeof folder_);
                takenSeq_.store(s, std::memory_order_release);
                publish_ = relist_ = settled_ = true;
                selected_ = staged_->selected;
                rewind();
                want_ = -1; sayFrames_ = 0;   // whatever was tapped belonged to the other project
                std::memset(added_, 0, sizeof added_);
                a01_.store(staged_->first, std::memory_order_relaxed);
            }
            else fresh_.store(true, std::memory_order_release);
            taking_.store(false, std::memory_order_release);
        }
        else if (!settled_)   // a project from version 0.1: four notes and no pads of ours
        {
            bool old = false;
            for (int i = 0; i < kScenes; ++i) old |= getInt(kNote0 + i) >= 0;
            if (old)
            {
                const tube_pad none = {};
                for (int n = 0; n < TUBE_NOTES; ++n) if (has(n)) setPad(n, none);
                for (int i = 0; i < kScenes; ++i) if (getInt(kNote0 + i) >= 0) setPad(getInt(kNote0 + i), demoPad(i));
            }
        }
        // a saved project remembers its buttons too. They aren't taps
        put(kForget, 0); put(kClear, 0); put(kChange, 0); put(kUp, 0); put(kUse, 0); put(kPrev, 0); put(kNext, 0); put(kCardsPrev, 0); put(kCardsNext, 0);
        for (int i = 0; i < TUBE_ROWS; ++i) put(kRow0 + i, picked_ == i);
        cardsAt_ = getInt(kCardsPage) % kBanks;   // the project remembers the bank
        if (getInt(kCardsPage) < 2 * kBanks)      // it's from version 0.3.1 or older (we save 16 to 23), or new: open where the pads are
            for (int p = TUBE_NOTES; p-- > 0;) if (has(noteAt(0, p))) cardsAt_ = p / kCards;
        int lit = -1;   // the pad or scene that was selected. The project remembers its place in the bank
        for (int i = 0; i < kCards; ++i) if (getBool(kCard0 + i)) lit = i;
        relist_ = true;
        showCards();
        const int there = lit < 0 ? -1 : cards_[lit].load(std::memory_order_relaxed);
        if (there >= 0 && selected_ == -2) selected_ = TUBE_NOTE(there);   // from before 0.3
        else if (there <= kSpare) want_ = kSpare - there;
        if (selected_ < 0 || !has(selected_)) selected_ = -1;
        for (int i = 0; i < kCards; ++i) put(kCard0 + i, lamp(i));
        modeShown_ = mode();
        put(kShow0, modeShown_ == TUBE_VIDEO_FULL); put(kShow0 + 1, modeShown_ == TUBE_VIDEO_PREVIEW); put(kShow0 + 2, modeShown_ == TUBE_VIDEO_OFF);
        for (int i = kNudge0; i <= kSetA1; ++i) put(i, 0);
        for (int i = kStep0; i <= kStepEnd; ++i) put(i, 0);
        put(kRemove, 0); put(kPutAs, std::min(1, getInt(kPutAs))); putAs_ = getInt(kPutAs);
        touchSeen_ = touches_.load(std::memory_order_relaxed); touching_ = false;
        for (int i = 0; i < kEdits; ++i) editSeen_[i] = get(editAt(i));
        showSelected();
        slideTo(first_);
        viewSeq_ = 0;   // show the list again
    }

    // ----- the VIDEOS page -------------------------------------------------------------------
    bool row(tube_row (&r)[TUBE_ROWS]) const { return stage_.view(&tube_view::row, reinterpret_cast<tube_row (&)[TUBE_ROWS]>(r)); }
    bool where(char (&w)[64]) const { return stage_.view(&tube_view::where, w); }

    // The slider's position belongs to the finger: we only move it when another folder opens.
    int lastFirst() const { return std::max(0, total_ - TUBE_ROWS); }
    void slideTo(int first)
    {
        first_ = std::min(first, lastFirst());
        if (lastFirst() > 0) put(kScroll, kScrollTop - (int)((int64_t)first_ * kScrollTop / lastFirst()));   // otherwise it's hidden
        slider_ = getInt(kScroll);
    }
    void readSlider()
    {
        const int at = getInt(kScroll);
        if (at == slider_) return;
        slider_ = at;
        const int first = (int)(((int64_t)(kScrollTop - at) * lastFirst() + kScrollTop / 2) / kScrollTop);
        if (first != first_) { first_ = first; stage_.tap(TUBE_SCROLL, first); }
    }
    // A finger on the list: a tap picks the row, a drag scrolls. The MPC sends where the finger is, but never that it was
    // lifted, so a short pause ends a touch.
    void readTouch(int frames)
    {
        constexpr double kRowPx = 62, kRowHeight = 54, kListPx = kRowPx * TUBE_ROWS - (kRowPx - kRowHeight), kSlop = 16;
        const uint32_t n = touches_.load(std::memory_order_relaxed);
        if (n != touchSeen_)
        {
            touchSeen_ = n;
            const double y = (1.0 - (double)get(kTouchY)) * kListPx;   // 1 is the top
            if (!touching_) { touching_ = true; dragged_ = false; touchFrom_ = y; touchFirst_ = first_; }
            touchIdle_ = 0;
            if (std::fabs(y - touchFrom_) > kSlop) dragged_ = true;
            if (!dragged_) return;
            const int first = std::min(lastFirst(), std::max(0, touchFirst_ + (int)std::lround((touchFrom_ - y) / kRowPx)));
            if (first != first_) { slideTo(first); stage_.tap(TUBE_SCROLL, first); }
        }
        else if (touching_ && (touchIdle_ += frames) > rate_ * 3 / 20)
        {
            touching_ = false;
            const int row = (int)(touchFrom_ / kRowPx);
            if (!dragged_ && row >= 0 && row < TUBE_ROWS && touchFrom_ - row * kRowPx <= kRowHeight) stage_.tap(TUBE_ROW, row);
        }
    }
    void turn(int by) { slideTo(std::max(0, first_ + by)); stage_.tap(TUBE_SCROLL, first_); }

    void followStage()   // the list changed, or a video was picked
    {
        const uint32_t s = stage_.viewSeq();
        if (s == viewSeq_ || (s & 1u) != 0) return;
        uint32_t browsing = 0, first = 0, total = 0, opened = 0;
        int32_t picked = -1;
        if (!stage_.view(&tube_view::first, first) || !stage_.view(&tube_view::total, total) || !stage_.view(&tube_view::opened, opened)) return;
        if (!row(rows_) || !stage_.view(&tube_view::browsing, browsing) || !stage_.view(&tube_view::picked, picked) || !stage_.view(&tube_view::pick, pick_) || !stage_.view(&tube_view::folder, incoming_)) return;
        if (stage_.viewSeq() != s) return;   // changed under our hands: next block
        viewSeq_ = s;
        picked_ = picked;
        if (std::strcmp(pick_, armed_) != 0) { std::memcpy(armed_, pick_, sizeof armed_); std::memset(added_, 0, sizeof added_); }   // tapped in the list: Add may add it again
        put(kBrowsing, browsing != 0);
        if (opened != opened_ || (int)total != total_) { opened_ = opened; total_ = (int)total; slideTo((int)first); put(kScrolls, lastFirst() > 0); }
        for (int i = 0; i < TUBE_ROWS; ++i)
        {
            put(kRowKind0 + i, (int)rows_[i].kind);
            put(kRow0 + i, picked == i);
            nudge(kRowName0 + i);
            nudge(kRowLength0 + i);
        }
        nudge(kWhere); nudge(kPage);
        if (incoming_[0] && std::strcmp(incoming_, folder_) != 0) { change(folder_, incoming_, sizeof folder_); stage_.folder(folder_); want_ = -1; relist_ = true; }
    }

    void readButtons()
    {
        const bool browsing = getBool(kBrowsing);
        for (int i = 0; i < TUBE_ROWS; ++i) if (tapped(kRow0 + i, picked_ == i)) stage_.tap(TUBE_ROW, i);
        if (tapped(kChange)) stage_.tap(TUBE_BROWSE);
        if (tapped(kUp) && browsing) stage_.tap(TUBE_UP);
        if (tapped(kUse) && browsing) stage_.tap(TUBE_USE);
        if (tapped(kPrev)) turn(-TUBE_ROWS);   // the page has a slider instead now. These still work, for anything that uses them
        if (tapped(kNext)) turn(TUBE_ROWS);
        readSlider();
        showMode();

        for (int i = 0; i < kCards; ++i)
            if (tapped(kCard0 + i, lamp(i)))
            {
                const int note = cards_[i].load(std::memory_order_relaxed);
                if (note >= 0) { want_ = -1; select(note == selectedNote() ? -1 : sameTake(note)); }
                else if (note <= kSpare)   // choose which built-in scene the next pad gets
                {
                    want_ = want_ == kSpare - note ? -1 : kSpare - note;
                    if (want_ >= 0) say(kSceneFor);
                    else sayFrames_ = 0;
                    selected_ = -1;
                    for (int k = 0; k < kCards; ++k) put(kCard0 + k, lamp(k));
                }
                else putHere(noteAt(cardsAt_, i));
            }
        if (tapped(kCardsPrev) && cardsAt_ > 0) bank(cardsAt_ - 1);
        if (tapped(kCardsNext) && cardsAt_ < kBanks - 1) bank(cardsAt_ + 1);
        bank(getInt(kCardsPage) % kBanks);
        put(kCardsPage, 2 * kBanks + cardsAt_);
        if (tapped(kSetA1))
        {
            if (wasPlaying_) say(kStopFirst);
            else if (settingA1()) sayFrames_ = 0;
            else { say(kHitA1); sayFrames_ = rate_ * 30; }
        }
        if (tapped(kClear))
        {
            if (selected_ >= 0 && has(selected_)) { clearPad(selectedNote()); say(kCleared); select(-1); }
            else say(kPickOne);
        }
        if (tapped(kForget) && used_ > 0)
        {
            if (said_ != kSure || sayFrames_ <= 0) { say(kSure); return; }
            sayFrames_ = 0;
            for (int n = 0; n < TUBE_NOTES; ++n) clearPad(n);
            if (pick_[0]) stage_.tap(TUBE_UNPICK);
            want_ = -1;
            select(-1);
        }
        readTakes();
    }
    void readTakes()   // the four numbers, what a hit plays, and Remove
    {
        const bool some = selected_ >= 0 && has(selected_);
        const int note = selectedNote();
        put(kVideos, some ? count(note) : 0);   // ours to say: whatever else sets it, it comes straight back
        if (getInt(kPutAs) != putAs_) { put(kPutAs, std::min(1, getInt(kPutAs))); putAs_ = getInt(kPutAs); say(kGoesInAs); }
        const int take = getInt(kTake), mode = getInt(kHits);
        if (take != takeShown_)
        {
            if (!some) say(kPickFirst);
            else if (!has(note + take * TUBE_NOTES)) say(kAddIt);
            else { select(note + take * TUBE_NOTES); stage_.tap(TUBE_PEEK, selected_ | TUBE_STILL_MIDDLE << 16); }
            showTake();
        }
        if (mode != modeOf(note))
        {
            if (some) setMode(note, mode); else say(kPickFirst);
            showTake();
        }
        if (tapped(kRemove))
        {
            if (!some) say(kPickFirst);
            else
            {
                const int slot = selected_;
                removeVideo(slot);
                selected_ = has(slot) ? slot : has(note) ? slot - TUBE_NOTES : -1;
                next_[note] = 0;
                say(kRemoved);
                showSelected();
            }
        }
    }
    int modeOf(int note) const { return note >= 0 && has(note) ? std::min<int>(pads_[note].how.mode, TUBE_MODE_RANDOM) : 0; }
    void showTake() { takeShown_ = selected_ < 0 ? 0 : TUBE_TAKE(selected_); put(kTake, takeShown_); put(kHits, modeOf(selectedNote())); }

    // ----- the PLAY and LOOK pages: settings of the selected pad ---------------------------------
    // The controls belong to the finger while they move. We only write them when another pad is selected, or a moment after.
    void setHow(const tube_how& how)
    {
        tube_pad p = pads_[selected_];
        p.how = how;
        settled_ = true;
        change(&pads_[selected_], &p, sizeof p);
        stage_.pad(selected_, p);   // not setPad: the PADS page doesn't change, and redrawing it on every move would swamp the MPC
    }
    static float near(float v, float to, float by) { return std::fabs(v - to) <= by ? to : std::round(v); }
    void putEdit(int i, float plain)
    {
        if (std::fabs(get(i) - plain) > (i <= kStop ? 2e-6f : 1e-4f)) { set(i, plain); notifyHostParameterChanged(i); }
        editSeen_[editOf(i)] = get(i);
    }
    void redraw(int i)   // new words for the same value (Start and Stop, once we know how long the video is). nudge() would move it
    {
        set(i, get(i) < .5f ? get(i) + 1e-6f : get(i) - 1e-6f);   // a few thousandths of a second in an hour
        notifyHostParameterChanged(i);
        editSeen_[editOf(i)] = get(i);
    }
    void showEdits()
    {
        if (selected_ < 0 || !has(selected_)) return;
        const tube_how& h = pads_[selected_].how;
        const uint32_t length = stage_.lengthMs(selected_);
        lengthSeen_ = length;
        if (length)
        {
            putEdit(kStart, std::min(1.f, (float)h.in_ms / (float)length));
            putEdit(kStop, h.out_ms ? std::min(1.f, (float)h.out_ms / (float)length) : 1.f);
        }
        putEdit(kSpeed, (float)std::abs(h.speed));
        putEdit(kColor, h.look.color); putEdit(kDark, h.look.dark); putEdit(kZoom, h.look.zoom);
        putEdit(kPosX, h.look.pos_x); putEdit(kPosY, (float)-h.look.pos_y);
        putEdit(kLayer, h.layer); putEdit(kGroup, h.group); putEdit(kAmount, h.look.key_amount); putEdit(kSoft, h.look.key_soft);
        int key = 0, behind = h.look.behind == BEHIND_MPC ? 3 : 0;
        for (int k = 1; k < 5; ++k) if (h.look.key && h.look.key_rgb == kKeys[k]) key = k;
        for (int b = 0; b < 3; ++b) if (h.look.behind != BEHIND_MPC && h.look.behind_rgb == kBacks[b]) behind = b;
        putEdit(kKey, (float)key); putEdit(kBehind, (float)behind);
        const int after = tube_after(h.style, getInt(kAfter));
        putEdit(kStyle, h.style == TUBE_STYLE_HELD ? 3.f : after == TUBE_AFTER_LOOP ? 1.f : after == TUBE_AFTER_HOLD ? 2.f : 0.f);
        putEdit(kReverse, h.speed < 0); putEdit(kFlipX, h.look.flip_x); putEdit(kFlipY, h.look.flip_y);
        putEdit(kInvert, h.look.invert); putEdit(kFit, h.look.fit == FIT_WHOLE);
    }
    int applyEdit(tube_how& h, int i, float v)   // which picture to show for it: TUBE_STILL_...
    {
        const double length = stage_.lengthMs(selected_), frame = std::max(1.0, stage_.frameMs(selected_));
        const double end = h.out_ms ? (double)h.out_ms : length;
        switch (i)
        {
            case kStart: if (length > 0) h.in_ms = (uint32_t)std::lround(std::max(0.0, std::min((double)v * length, end - frame))); return TUBE_STILL_START;
            case kStop:
                if (length > 0) { const double ms = std::max((double)v * length, h.in_ms + frame); h.out_ms = ms >= length - frame / 2 ? 0u : (uint32_t)std::lround(ms); }
                return TUBE_STILL_STOP;
            case kSpeed: h.speed = (int16_t)((h.speed < 0 ? -1 : 1) * (int)near(v, 100, 4)); return TUBE_STILL_NO;
            case kReverse: h.speed = (int16_t)(v >= .5f ? -std::abs(h.speed) : std::abs(h.speed)); return TUBE_STILL_NO;
            case kStyle: h.style = (uint8_t)(TUBE_STYLE_ONCE + (int)std::lround(v)); return TUBE_STILL_NO;
            case kColor: h.look.color = (uint8_t)near(v, 100, 4); break;
            case kDark: h.look.dark = (uint8_t)std::lround(v); break;
            case kZoom: h.look.zoom = (uint16_t)near(v, 100, 2); break;
            case kPosX: h.look.pos_x = (int8_t)near(v, 0, 5); break;
            case kPosY: h.look.pos_y = (int8_t)-near(v, 0, 5); break;
            case kFlipX: h.look.flip_x = v >= .5f; break;
            case kFlipY: h.look.flip_y = v >= .5f; break;
            case kInvert: h.look.invert = v >= .5f; break;
            case kLayer: h.layer = (uint8_t)std::lround(v); return TUBE_STILL_NO;
            case kGroup: h.group = (uint8_t)std::lround(v); return TUBE_STILL_NO;
            case kAmount: h.look.key_amount = (uint8_t)std::lround(v); break;
            case kSoft: h.look.key_soft = (uint8_t)std::lround(v); break;
            case kKey: { const int k = (int)std::lround(v); h.look.key = k > 0; if (k > 0) h.look.key_rgb = kKeys[k]; break; }
            case kBehind: { const int b = (int)std::lround(v); h.look.behind = b == 3 ? BEHIND_MPC : BEHIND_COLOR; if (b < 3) h.look.behind_rgb = kBacks[b]; break; }
            case kFit: h.look.fit = v >= .5f ? FIT_WHOLE : FIT_FILL; break;
        }
        return TUBE_STILL_MIDDLE;
    }
    static void takeSettings(tube_how& to, const tube_how& from, bool range)   // everything but which built-in scene it is
    {
        const uint8_t scene = to.scene, mode = to.mode;
        const uint32_t in = to.in_ms, out = to.out_ms;
        to = from;
        to.scene = scene; to.mode = mode;
        if (!range) { to.in_ms = in; to.out_ms = out; }
    }
    void readEdits(int frames)
    {
        const bool some = selected_ >= 0 && has(selected_);
        tube_how how = some ? pads_[selected_].how : tube_how_plain();
        int still = TUBE_STILL_NO;
        bool changed = false, buttons = false;
        for (int i = 0; i < kEdits; ++i)
        {
            const float v = get(editAt(i));
            if (v == editSeen_[i]) continue;
            editSeen_[i] = v;
            if (some) { still = std::max(still, applyEdit(how, editAt(i), v)); changed = true; }
        }
        for (int i = 0; i < 2 * kSliders; ++i)
        {
            if (!tapped(i < 2 * kSliders1 ? kNudge0 + i : kStep0 + i - 2 * kSliders1) || !some) continue;
            const int slider = i < 2 * kSliders1 ? kStart + i / 2 : kLayer + i / 2 - kSliders1, by = i % 2 ? 1 : -1;
            const double length = stage_.lengthMs(selected_), frame = stage_.frameMs(selected_);
            if (slider <= kStop)
            {
                if (length <= 0 || frame <= 0) continue;
                const double at = slider == kStart ? how.in_ms : how.out_ms ? (double)how.out_ms : length;
                still = applyEdit(how, slider, (float)(std::max(0.0, (std::round(at / frame) + by) * frame) / length));
            }
            else if (slider == kLayer || slider == kGroup)
            {
                const int was = slider == kLayer ? how.layer : how.group;
                applyEdit(how, slider, (float)std::min(slider == kLayer ? 9 : 32, std::max(0, was + by)));
            }
            else
            {
                const int was = slider == kAmount ? how.look.key_amount : slider == kSoft ? how.look.key_soft : slider == kSpeed ? std::abs(how.speed) : slider == kColor ? how.look.color : slider == kDark ? how.look.dark : how.look.zoom;
                const int low = slider == kSpeed ? 25 : slider == kZoom ? 100 : 0, high = slider == kSpeed || slider == kZoom ? 400 : slider == kColor ? 200 : 100;
                still = applyEdit(how, slider, (float)std::min(high, std::max(low, was + 5 * by)));
            }
            changed = buttons = true;
        }
        if (tapped(kCenter) && some) { how.look.pos_x = how.look.pos_y = 0; still = TUBE_STILL_MIDDLE; changed = buttons = true; }
        if (tapped(kCopy))
        {
            if (some) { copied_ = how; std::memcpy(copiedPath_, pads_[selected_].path, sizeof copiedPath_); say(kCopied); }
            else say(kPickFirst);
        }
        if (tapped(kPaste))
        {
            if (!copiedPath_[0]) say(kCopyFirst);
            else if (!some) say(kPickFirst);
            else   // start and stop only make sense in the same video
            {
                takeSettings(how, copied_, std::strcmp(copiedPath_, pads_[selected_].path) == 0 && how.scene == copied_.scene);
                still = TUBE_STILL_MIDDLE; changed = buttons = true; say(kPasted);
            }
        }
        if (tapped(kReset))
        {
            if (!some) say(kPickFirst);
            else if (said_ != kSureReset || sayFrames_ <= 0) say(kSureReset);
            else
            {
                sayFrames_ = 0;
                takeSettings(how, how.scene ? demoPad(how.scene - 1).how : tube_how_plain(), true);
                still = TUBE_STILL_MIDDLE; changed = buttons = true;
            }
        }
        if (changed)
        {
            setHow(how);
            if (still != TUBE_STILL_NO) stage_.tap(TUBE_PEEK, selected_ | still << 16);
            editing_ = true; editIdle_ = 0;
        }
        if (buttons || (editing_ && (editIdle_ += frames) > rate_ * 3 / 10)) { editing_ = false; showEdits(); }   // where it really ended up
        else if (some && !editing_ && lengthSeen_ != stage_.lengthMs(selected_)) { showEdits(); redraw(kStart); redraw(kStop); }   // its copy is ready: now we know how long it is
    }

    void putDown(int frames)   // a video that was tapped stops waiting for pads a few seconds after the last one
    {
        if (pickLeft_ <= 0) return;
        if (!pick_[0]) { pickLeft_ = 0; return; }
        if ((pickLeft_ -= frames) <= 0) { pickLeft_ = 0; stage_.tap(TUBE_UNPICK); }
    }

    bool settingA1() const { return said_ == kHitA1 && sayFrames_ > 0; }
    void noteOn(int note, int velocity = 100)
    {
        if (settingA1() && !wasPlaying_)
        {
            // the page stays as it is, and the notes move: what's on A01 now plays from the pad you hit
            const int by = (note - a01_.load(std::memory_order_relaxed) + TUBE_NOTES) % TUBE_NOTES;
            if (by)
            {
                for (int n = 0; n < TUBE_SLOTS; ++n) moved_[n - TUBE_NOTE(n) + (n + by) % TUBE_NOTES] = pads_[n];
                stage_.clear();
                change(pads_, moved_, sizeof pads_);
                std::memset(added_, 0, sizeof added_);   // those notes mean other pads now
                a01_.store(note, std::memory_order_relaxed);
                if (selected_ >= 0) selected_ = selected_ - TUBE_NOTE(selected_) + (selected_ + by) % TUBE_NOTES;
                rewind();
                settled_ = true;
                publishAll();
            }
            bank(0);
            relist_ = true;
            saidNote_.store(note, std::memory_order_relaxed);
            say(kA1Set);
            return;
        }
        // Putting the video that was tapped in the list on pads. Replace: it takes the place of the pad's video (the one the
        // pages are changing, if it's this pad; otherwise its first). Add: it becomes the pad's next video. Either way a
        // pad gets it once for every time it's tapped in the list: hit the pad again and it plays. While a sequence
        // plays, a pad with a video keeps what it has: those notes may not come from your fingers.
        if (pick_[0] && !(wasPlaying_ && has(note)))
        {
            const int n = count(note);
            const bool add = putAs_ > 0 && n > 0;
            const int slot = add ? (n < TUBE_TAKES ? note + n * TUBE_NOTES : -1) : note == selectedNote() && has(selected_) ? selected_ : note;
            if (!added_[note] && (add || std::strcmp(pads_[slot].path, pick_) != 0))
            {
                pickLeft_ = rate_ * 4;
                saidNote_.store(note, std::memory_order_relaxed);
                if (slot < 0) { say(kFull); return; }
                tube_pad p = pads_[slot];
                if (!has(slot)) p.how = tube_how_plain();
                p.how.in_ms = p.how.out_ms = 0;   // another video: its own start and end, same look
                p.how.scene = 0;
                std::memcpy(p.path, pick_, sizeof p.path);
                setPad(slot, p);
                added_[note] = true;
                select(slot);
                saidTake_.store(n + 1, std::memory_order_relaxed);
                say(add ? kAdded : kPutOn);
                return;
            }
        }
        const unsigned spare = want_ >= 0 || !has(note) ? spareScenes() : 0u;
        const bool chosen = want_ >= 0 && (spare >> want_ & 1u);
        if (chosen || !has(note))
        {
            int scene = chosen ? want_ : 0;
            if (!spare) { say(kNothing); if (!wasPlaying_) turnTo(note); return; }
            for (int i = 0; i < kCards && !chosen; ++i)   // the scene the page shows on this pad, or the next one
                if (noteAt(cardsAt_, i) == note && cards_[i].load(std::memory_order_relaxed) <= kSpare) scene = kSpare - cards_[i].load(std::memory_order_relaxed);
            if (!(spare >> scene & 1u)) scene = 0;
            while (!(spare >> scene & 1u)) ++scene;
            setPad(note, demoPad(scene));
            sayFrames_ = 0;
        }
        want_ = -1;
        if (!wasPlaying_ || selected_ < 0) select(sameTake(note));   // a running sequence doesn't take the page away from you
        if (!getBool(kVideo)) return;
        const int play = choose(note, velocity);
        if (play >= 0) stage_.hit(play, !wasPlaying_ && count(note) == 1);   // with more videos, a second hit is for the next one
        else if (const int slot = loadingSlot(note); slot >= 0) stage_.loading(slot);   // the screen shows how far it is
        else say(kNotYet);
    }
    unsigned spareScenes() const   // a brand new MPC Tube gives its four built-in scenes to the first four notes. A bit for each one left
    {
        if (folder_[0]) return 0;
        unsigned spare = (1u << kScenes) - 1;
        for (const tube_pad& p : pads_)
        {
            if (!p.path[0]) continue;
            if (!isDemo(p)) return 0;
            spare &= ~(1u << sceneOf(p));
        }
        return spare;
    }

    // ----- the PADS page: one bank of pads, where they are on the MPC ---------
    int noteAt(int bank, int pad) const { return (a01_.load(std::memory_order_relaxed) + bank * kCards + pad) % TUBE_NOTES; }
    int padOf(int note) const { return (note - a01_.load(std::memory_order_relaxed) + TUBE_NOTES) % TUBE_NOTES; }   // 0 is A01, 127 is H16
    std::string place(int note) const   // "A01 C2"
    {
        note = TUBE_NOTE(note);
        char b[16];
        std::snprintf(b, sizeof b, "%c%02d ", 'A' + padOf(note) / kCards, padOf(note) % kCards + 1);
        return b + noteName(note);
    }
    void bank(int b) { if (b != cardsAt_) { cardsAt_ = b; put(kCardsPage, 2 * kBanks + b); relist_ = true; } }
    void turnTo(int note) { bank(padOf(note) / kCards); }
    void putHere(int note)   // an empty pad was tapped on the page: it gets the chosen video or scene, without playing it
    {
        if (pick_[0]) { noteOn(note); return; }
        if (want_ < 0 || !(spareScenes() >> want_ & 1u)) { say(kNothing); return; }
        setPad(note, demoPad(want_));
        want_ = -1; sayFrames_ = 0;
        select(note);
    }
    bool lamp(int card) const { const int n = cards_[card].load(std::memory_order_relaxed); return n >= 0 ? n == selectedNote() : n <= kSpare && kSpare - n == want_; }
    int sameTake(int note) const { const int slot = note + takeShown_ * TUBE_NOTES; return has(slot) ? slot : note; }   // stay on video 2 when another pad has one too
    void select(int note)   // a slot, or -1
    {
        if (note >= 0) turnTo(TUBE_NOTE(note));
        if (note == selected_) return;
        selected_ = note;
        for (int i = 0; i < kCards; ++i) put(kCard0 + i, lamp(i));
        showSelected();
    }
    void showSelected()
    {
        editing_ = false;
        selectedShown_.store(selected_ >= 0 && has(selected_) ? selected_ : -1, std::memory_order_relaxed);
        const int videos = selected_ < 0 ? 0 : count(selectedNote());
        videos_.store(videos, std::memory_order_relaxed);
        put(kVideos, videos);
        for (int k = 0; k < TUBE_TAKES; ++k) nudge(kTakeName0 + k);
        showTake();
        showEdits();
        nudge(kTitle); redraw(kStart); redraw(kStop);
    }
    void showCards()
    {
        if (relist_)
        {
            relist_ = false;
            showSelected();
            used_ = 0;
            for (int n = 0; n < TUBE_NOTES; ++n) used_ += has(n);
            int list[kCards], scene = 0;
            const unsigned spare = spareScenes();   // these wait on the first empty pads
            for (int i = 0; i < kCards; ++i)
            {
                const int n = noteAt(cardsAt_, i);
                while (scene < kScenes && !(spare >> scene & 1u)) ++scene;
                list[i] = has(n) ? n : scene < kScenes ? kSpare - scene++ : -1;
            }
            put(kCardsPage, 2 * kBanks + cardsAt_);
            for (int i = 0; i < kCards; ++i)
            {
                cards_[i].store(list[i], std::memory_order_relaxed);
                counts_[i].store(list[i] < 0 ? 0 : count(list[i]), std::memory_order_relaxed);
                nudge(kCardNote0 + i); nudge(kCardName0 + i); nudge(kCardMore0 + i);
                put(kCard0 + i, lamp(i));
            }
        }
        int copying = -1;
        for (int i = 0; i < kCards; ++i)
        {
            const int n = cards_[i].load(std::memory_order_relaxed);
            const uint32_t v = n <= kSpare ? stage_.demo() : n < 0 ? 0u : padInfo(n);
            if (v != infoSeen_[i]) { infoSeen_[i] = v; nudge(kCardMore0 + i); }
            if ((v & 255u) == TUBE_PAD_COPYING && n >= 0) copying = (int)(v >> 8);
        }
        if (copying_.exchange(copying, std::memory_order_relaxed) != copying && statusShown_.load(std::memory_order_relaxed) == kCopying) statusSent_ = false;
    }
    static std::string shorten(const std::string& s, size_t most)   // keeps the end, and never cuts a character in half
    {
        std::vector<size_t> at;
        for (size_t i = 0; i < s.size(); ++i) if ((s[i] & 0xC0) != 0x80) at.push_back(i);
        if (at.size() <= most) return s;
        return s.substr(0, at[most / 2 - 1]) + "..." + s.substr(at[at.size() - (most / 2 - 2)]);
    }
    static std::string noteName(int n)   // 60 is C3 on the MPC
    {
        static const char* const names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        return names[n % 12] + std::to_string(n / 12 - 2);
    }
    uint32_t padInfo(int note) const   // how a pad's copies are doing: the one that still needs the longest, or has a problem
    {
        uint32_t worst = stage_.info(note);
        for (int slot = note + TUBE_NOTES; slot < TUBE_SLOTS; slot += TUBE_NOTES)
        {
            static const uint8_t rank[8] = { 0, 1, 6, 7, 0, 5, 4, 3 };   // TUBE_PAD_NONE, LOOKING, QUEUED, COPYING, READY, MISSING, FAILED, FULL
            const uint32_t v = stage_.info(slot);
            if (rank[v & 7u] > rank[worst & 7u]) worst = v;
        }
        return worst;
    }
    std::string cardMore(int note, int videos) const { return copyState(padInfo(note), videos > 1 ? std::to_string(videos) + " videos" : wrap(padName(note), true)); }
    static std::string copyState(uint32_t v, const std::string& otherwise)   // about 12 characters fit
    {
        switch (v & 255u)
        {
            case TUBE_PAD_QUEUED:  return "Waiting";
            case TUBE_PAD_COPYING: return "Loading " + std::to_string(v >> 8) + "%";
            case TUBE_PAD_MISSING: return "Not found";
            case TUBE_PAD_FAILED:  return "Can't play";
            case TUBE_PAD_FULL:    return "Drive full";
            default:               return otherwise;
        }
    }
    // A pad has room for two lines of 12 characters. A long name keeps its end: that's where the numbers are.
    static std::string wrap(const std::string& s, bool second)
    {
        constexpr size_t kLine = 12;
        std::vector<size_t> at;   // where each character starts: they can be several bytes
        for (size_t i = 0; i < s.size(); ++i) if ((s[i] & 0xC0) != 0x80) at.push_back(i);
        const size_t n = at.size();
        at.push_back(s.size());
        if (n <= kLine) return second ? std::string(" ") : s;
        size_t cut = kLine, next = kLine;
        for (size_t i = kLine; i >= 4; --i)
            if (s[at[i]] == ' ') { cut = i; next = i + 1; break; }
            else if (i < kLine && (s[at[i]] == '_' || s[at[i]] == '-')) { cut = next = i + 1; break; }
        if (!second) return s.substr(0, at[cut]);
        if (n - next <= kLine) return s.substr(at[next]);
        return "..." + s.substr(at[n - (kLine - 2)]);
    }
    std::string padName(int note) const
    {
        tube_pad p = {};
        copyOut(&p, &pads_[note], sizeof p, false);
        if (isDemo(p)) return kSceneNames[sceneOf(p)];
        std::string s = p.path;
        s = s.substr(s.find_last_of('/') + 1);
        s = s.substr(0, s.find_last_of('.'));
        return s.empty() ? std::string(" ") : s;
    }

    // ----- the status line. A code goes to formatValue, and nudging the parameter makes the MPC read the words again
    enum { kArmed = 100, kOff, kPutOn, kNothing, kNotYet, kCleared, kPickOne, kNoPads, kScenesSoon, kSure, kSceneFor, kCopying, kCopied, kPasted, kCopyFirst, kPickFirst, kSureReset, kHitA1, kA1Set, kStopFirst, kGoesInAs, kAddIt, kAdded, kFull, kRemoved };
    void say(int what) { said_ = what; sayFrames_ = rate_ * 5 / 2; ++saidCount_; }
    void showStatus(int frames)
    {
        if (sayFrames_ > 0) sayFrames_ -= frames;
        int s = (int)stage_.status();
        if (s == StageLink::Ready)
        {
            if (sayFrames_ > 0) s = said_;
            else if (pick_[0]) s = kArmed;
            else if (copying_.load(std::memory_order_relaxed) >= 0) s = kCopying;
            else if (!getBool(kVideo)) s = kOff;
            else if (used_ == 0) s = folder_[0] ? kNoPads : stage_.demo() >= TUBE_PAD_READY ? s : (int)kScenesSoon;
        }
        if (s != statusShown_.load(std::memory_order_relaxed) || !statusSent_ || (sayFrames_ > 0 && saidCount_ != saidShown_))
        {
            statusShown_.store(s, std::memory_order_relaxed);
            statusSent_ = true;
            saidShown_ = saidCount_;
            nudge(kStatus);
        }
        if ((sinceInfo_ += frames) < rate_ / 5) return;   // five times a second at most
        sinceInfo_ = 0;
        const uint32_t n = stage_.shown();
        if (n == infoCount_) return;
        infoCount_ = n;
        infoShown_.store(stage_.lastMs(), std::memory_order_relaxed);
        nudge(kInfo);
    }
    std::string statusText(int s) const   // 31 characters at most
    {
        switch (s)
        {
            case kArmed:                   return getInt(kPutAs) ? "Now hit the pads to add it" : "Now hit the pads to put it on";
            case kPutOn:                   return "It's on " + place(saidNote_.load(std::memory_order_relaxed)).substr(0, 3) + ". Hit more pads";
            case kGoesInAs:                return getInt(kPutAs) ? "A hit adds it to the pad" : "A hit replaces the pad's video";
            case kAddIt:                   return "Add it on the VIDEOS page";
            case kAdded:                   return "Added. " + place(saidNote_.load(std::memory_order_relaxed)).substr(0, 3) + " has " + std::to_string(saidTake_.load(std::memory_order_relaxed)) + " videos";
            case kFull:                    return place(saidNote_.load(std::memory_order_relaxed)).substr(0, 3) + " is full: " + std::to_string(TUBE_TAKES) + " videos";
            case kRemoved:                 return "Video removed";
            case kNothing:                 return "Nothing on that pad yet";
            case kNotYet:                  return "Not ready yet. See PADS";
            case kCleared:                 return "Pad cleared";
            case kPickOne:                 return "Tap a pad here first";
            case kCopying:                 return "Loading " + std::to_string(std::max(0, copying_.load(std::memory_order_relaxed))) + "%. Then it can play";
            case kCopied:                  return "Copied. Hit a pad, then Paste";
            case kPasted:                  return "Pasted";
            case kCopyFirst:               return "Copy a pad's settings first";
            case kPickFirst:               return "Hit a pad first";
            case kSureReset:               return "Tap again to reset it";
            case kSceneFor:                return "Now hit the pad for it";
            case kHitA1:                   return "Now hit pad A1";
            case kA1Set:                   return "Lined up. A1 is " + noteName(saidNote_.load(std::memory_order_relaxed));
            case kStopFirst:               return "Stop the sequence first";
            case kSure:                    return "Tap again to clear them all";
            case kNoPads:                  return "Tap a video, then hit a pad";
            case kScenesSoon:              return "Preparing the built-in scenes";
            case kOff:                     return "Video is off";
            case StageLink::Waiting:       return "Getting ready";
            case StageLink::Loading:       return "Starting the video player";
            case StageLink::Ready:         return "Ready. Hit a pad";
            case StageLink::Elsewhere:     return "Already on another track";
            case StageLink::Needs64:       return "Needs a 64-bit MPC";
            case StageLink::NoFile:        return "Can't start the video player";
            case StageLink::NoScreen:      return "Can't reach the screen";
            case StageLink::ScreenTrouble: return "Screen too slow. Video stopped";
            case StageLink::NoMemory:      return "Not enough free memory";
            case StageLink::Crashing:      return "The video player keeps stopping";
            default:                       return " ";
        }
    }

    StageLink stage_;
    // audio thread, copied out by the UI thread (seq_)
    uint32_t seq_ = 0;
    tube_pad pads_[TUBE_SLOTS];
    char folder_[TUBE_PATH] = {};
    // a loaded project on its way to the audio thread
    std::unique_ptr<Project> staged_;
    std::atomic<uint32_t> stagedSeq_{0}, takenSeq_{0};
    std::atomic<bool> taking_{false}, fresh_{true};
    // audio thread
    bool settled_ = false;   // we have pads of our own: version 0.1's notes no longer count
    bool told_ = false, publish_ = false, relist_ = true, wasPlaying_ = false, statusSent_ = false;
    std::atomic<int> a01_{kFirst};   // the note pad A1 plays
    tube_pad moved_[TUBE_SLOTS];     // room for Set A1 to move the pads
    bool sent_[TUBE_SLOTS] = {};     // slots the stage knows something about
    uint8_t next_[TUBE_NOTES];       // Cycle: the next video
    int16_t last_[TUBE_NOTES] = {};  // Random: the slot that played last
    uint32_t dice_ = 0x54554245;
    int takeShown_ = 0, putAs_ = 0;
    double beat_ = 0;   // where the song was, in quarter notes
    int rate_ = 44100, selected_ = -1, picked_ = -1, cardsAt_ = 0 /* the bank on the page */, used_ = 0;
    int said_ = 0, sayFrames_ = 0, saidCount_ = 0, saidShown_ = 0, sinceInfo_ = 0;
    // the PLAY and LOOK pages
    float editSeen_[kEdits] = {};
    bool editing_ = false;
    int editIdle_ = 0;
    uint32_t lengthSeen_ = 0;
    tube_how copied_ = {};
    char copiedPath_[TUBE_PATH] = {};
    // a finger on the list
    std::atomic<uint32_t> touches_{0};
    uint32_t touchSeen_ = 0;
    bool touching_ = false, dragged_ = false;
    double touchFrom_ = 0;
    int touchFirst_ = 0, touchIdle_ = 0, pickLeft_ = 0;
    int want_ = -1;   // the built-in scene tapped on the PADS page: the next pad gets it
    int modeShown_ = -1, first_ = 0, total_ = 0, slider_ = kScrollTop;   // first_: the video we asked to see on the top row
    uint32_t opened_ = ~0u;
    uint32_t viewSeq_ = 0, infoCount_ = 0, infoSeen_[kCards];
    char pick_[TUBE_PATH] = {}, incoming_[TUBE_PATH] = {};
    char armed_[TUBE_PATH] = {};     // pick_ as we last saw it
    bool added_[TUBE_NOTES] = {};    // pads that got the tapped video already: another hit plays it
    tube_row rows_[TUBE_ROWS] = {};
    // written by the audio thread, read for the words
    std::atomic<int> cards_[kCards], counts_[kCards], videos_{0}, saidTake_{1};
    std::atomic<int> selectedShown_{-1}, copying_{-1},  saidNote_{0}, statusShown_{0}, infoShown_{0};
};

} // namespace

MPC_PLUGIN_ENTRY(MPCTube)

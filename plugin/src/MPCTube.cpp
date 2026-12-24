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
    kCount = kCardMore0 + kCards
};
const char* const kSceneNames[kScenes] = { "Night Drive", "Mirror Ball", "Levels", "Tunnel" };
const char kDemo[] = TUBE_DEMO "neon-night.mp4";
constexpr uint32_t kSceneMs = 2000;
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
        for (tube_pad& p : pads_) p = {};
        for (uint32_t& i : infoSeen_) i = 0;
        for (auto& c : cards_) c.store(-1, std::memory_order_relaxed);
    }

    void prepare(double sampleRate, int) override
    {
        rate_ = (int)sampleRate;
        stage_.start();
        if (!told_ && stage_.linked()) { told_ = true; publish_ = true; }
    }
    void reset() override { fresh_.store(true, std::memory_order_release); }   // any thread: process() does the work

    void process(mpc::ProcessContext& ctx) override   // the framework has already filled the outputs with silence
    {
        stage_.playing();
        stage_.settings((uint32_t)mode(), getInt(kAfter));

        // STOP always gives the MPC's screen back.
        if (wasPlaying_ && !ctx.transport.playing) stage_.clear();
        wasPlaying_ = ctx.transport.playing;

        if (fresh_.exchange(false, std::memory_order_acq_rel)) settleIn();
        if (publish_) publishAll();
        followStage();
        readButtons();
        for (int i = 0; i < ctx.numMidiEvents; ++i)
        {
            if (ctx.midi[i].isNoteOn()) noteOn(ctx.midi[i].note());
            else if (ctx.midi[i].isNoteOff()) { if (has(ctx.midi[i].note())) stage_.off(ctx.midi[i].note()); }
        }
        showCards();
        showStatus(ctx.numFrames);
    }

    // ----- the project ----------------------------------------------------------------------
    // "TUBE", version, folder, then for each pad: note, size of `how`, `how`, path. Sizes in front, so a later version can
    // add settings and an older one can still read the rest.
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        tube_pad pad = {};
        std::vector<uint8_t> pads;
        char folder[TUBE_PATH];
        uint32_t n = 0;
        // A project that was just loaded may not have reached the audio thread yet: save that one
        const bool waiting = stagedSeq_.load(std::memory_order_acquire) != takenSeq_.load(std::memory_order_acquire);
        copyOut(folder, waiting ? staged_->folder : folder_, sizeof folder, waiting);
        for (int note = 0; note < TUBE_NOTES; ++note)
        {
            copyOut(&pad, waiting ? &staged_->pads[note] : &pads_[note], sizeof pad, waiting);
            if (!pad.path[0]) continue;
            ++n;
            pads.push_back((uint8_t)note);
            put16(pads, sizeof pad.how);
            const uint8_t* h = reinterpret_cast<const uint8_t*>(&pad.how);
            pads.insert(pads.end(), h, h + sizeof pad.how);
            putText(pads, pad.path);
        }
        const char magic[4] = { 'T', 'U', 'B', 'E' };
        out.insert(out.end(), magic, magic + 4);
        put16(out, 1);
        putText(out, folder);
        put16(out, n);
        out.insert(out.end(), pads.begin(), pads.end());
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
        for (uint32_t i = 0; i < n; ++i)
        {
            uint32_t howSize = 0;
            if (at >= size) return;
            const int note = d[at++] & 127;
            tube_pad& pad = p->pads[note];
            pad.how = tube_how_plain();
            if (!get16(howSize) || at + howSize > size) return;
            std::memcpy(&pad.how, d + at, std::min<size_t>(howSize, sizeof pad.how));
            at += howSize;
            if (!getText(pad.path)) return;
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
            if (note <= kSpare) out = more ? copyState(stage_.demo(), " ") : i < kCardName0 ? "Hit a pad" : kSceneNames[kSpare - note];
            else out = note < 0 ? std::string(" ") : more ? cardMore(note) : i < kCardName0 ? noteName(note) : wrap(padName(note), false);
            return true;
        }
        if (i == kCardsPage) { const int p = cardsPages_.load(std::memory_order_relaxed); out = std::to_string((p & 255) + 1) + " of " + std::to_string((p >> 8) + 1); return true; }
        return false;
    }

private:
    struct Project { char folder[TUBE_PATH]; tube_pad pads[TUBE_NOTES]; Project() { std::memset(static_cast<void*>(this), 0, sizeof *this); } };

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "MPC Tube";
        i.vendor = "Slow Ops";
        i.uniqueId = MPC_FOURCC('S', 'M', 't', 'b');
        i.version = 202;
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
    bool has(int note) const { return pads_[note].path[0] != 0; }
    static bool isDemo(const tube_pad& p) { return std::strncmp(p.path, TUBE_DEMO, sizeof TUBE_DEMO - 1) == 0; }
    void setPad(int note, const tube_pad& p)
    {
        settled_ = true;
        change(&pads_[note], &p, sizeof p);
        stage_.pad(note, p);
        relist_ = true;
    }
    static tube_pad demoPad(int scene)
    {
        tube_pad p = {};
        p.how = tube_how_plain();
        p.how.in_ms = (uint32_t)scene * kSceneMs;
        p.how.out_ms = p.how.in_ms + kSceneMs;
        std::memcpy(p.path, kDemo, sizeof kDemo);
        return p;
    }
    void publishAll()
    {
        publish_ = false;
        for (int n = 0; n < TUBE_NOTES; ++n) stage_.pad(n, pads_[n]);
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
                change(pads_, staged_->pads, sizeof pads_);
                change(folder_, staged_->folder, sizeof folder_);
                takenSeq_.store(s, std::memory_order_release);
                publish_ = relist_ = settled_ = true;
                selected_ = -1;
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
        int lit = -1;   // the pad or scene that was selected. The project only remembers its place on the page
        for (int i = 0; i < kCards; ++i) if (getBool(kCard0 + i)) lit = i;
        relist_ = true;
        showCards();
        const int there = lit < 0 || cardsLast_ > 0 ? -1 : cards_[lit].load(std::memory_order_relaxed);
        if (there >= 0) selected_ = there;
        else if (there <= kSpare) want_ = kSpare - there;
        for (int i = 0; i < kCards; ++i) put(kCard0 + i, lamp(i));
        modeShown_ = mode();
        put(kShow0, modeShown_ == TUBE_VIDEO_FULL); put(kShow0 + 1, modeShown_ == TUBE_VIDEO_PREVIEW); put(kShow0 + 2, modeShown_ == TUBE_VIDEO_OFF);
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
                if (note >= 0) { want_ = -1; select(note == selected_ ? -1 : note); }
                else if (note <= kSpare)   // choose which built-in scene the next pad gets
                {
                    want_ = want_ == kSpare - note ? -1 : kSpare - note;
                    if (want_ >= 0) say(kSceneFor);
                    else sayFrames_ = 0;
                    selected_ = -1;
                    for (int k = 0; k < kCards; ++k) put(kCard0 + k, lamp(k));
                }
            }
        if (tapped(kCardsPrev) && cardsAt_ > 0) { --cardsAt_; relist_ = true; }
        if (tapped(kCardsNext) && cardsAt_ < cardsLast_) { ++cardsAt_; relist_ = true; }
        const tube_pad none = {};
        if (tapped(kClear))
        {
            if (selected_ >= 0 && has(selected_)) { setPad(selected_, none); say(kCleared); select(-1); }
            else say(kPickOne);
        }
        if (tapped(kForget) && cards_[0].load(std::memory_order_relaxed) >= 0)
        {
            if (said_ != kSure || sayFrames_ <= 0) { say(kSure); return; }
            sayFrames_ = 0;
            for (int n = 0; n < TUBE_NOTES; ++n) if (has(n)) setPad(n, none);
            if (pick_[0]) stage_.tap(TUBE_UNPICK);
            want_ = -1;
            select(-1);
        }
    }

    void noteOn(int note)
    {
        if (pick_[0])   // putting a video on pads. Don't play: it would cover the page
        {
            tube_pad p = pads_[note];
            if (!has(note)) p.how = tube_how_plain();
            if (std::strcmp(p.path, pick_) != 0) { p.how.in_ms = 0; p.how.out_ms = 0; }   // another video: its own start and end, same look
            std::memcpy(p.path, pick_, sizeof p.path);
            setPad(note, p);
            select(note);
            saidNote_.store(note, std::memory_order_relaxed);
            say(kPutOn);
            return;
        }
        const unsigned spare = want_ >= 0 || !has(note) ? spareScenes() : 0u;
        const bool chosen = want_ >= 0 && (spare >> want_ & 1u);
        if (chosen || !has(note))
        {
            int scene = chosen ? want_ : 0;
            if (!spare) { say(kNothing); return; }
            while (!(spare >> scene & 1u)) ++scene;
            setPad(note, demoPad(scene));
            sayFrames_ = 0;
        }
        want_ = -1;
        select(note);
        if (!getBool(kVideo)) return;
        const uint32_t state = stage_.info(note) & 255u;
        if (state == TUBE_PAD_READY || state == TUBE_PAD_NONE || state == TUBE_PAD_LOOKING) stage_.hit(note, !wasPlaying_);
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
            spare &= ~(1u << (p.how.in_ms / kSceneMs) % kScenes);
        }
        return spare;
    }

    // ----- the PADS page: the pads in use, lowest at the bottom left, like the pads themselves ---------
    bool lamp(int card) const { const int n = cards_[card].load(std::memory_order_relaxed); return n >= 0 ? n == selected_ : n <= kSpare && kSpare - n == want_; }
    void select(int note)
    {
        if (note == selected_) return;
        selected_ = note;
        if (note >= 0 && has(note))   // turn to its page
        {
            int before = 0;
            for (int n = 0; n < note; ++n) before += has(n);
            if (before / kCards != cardsAt_) { cardsAt_ = before / kCards; relist_ = true; }
        }
        for (int i = 0; i < kCards; ++i) put(kCard0 + i, lamp(i));
    }
    void showCards()
    {
        if (relist_)
        {
            relist_ = false;
            int total = 0, at = 0;
            for (int n = 0; n < TUBE_NOTES; ++n) total += has(n);
            cardsLast_ = total > 0 ? (total - 1) / kCards : 0;
            if (cardsAt_ > cardsLast_) cardsAt_ = cardsLast_;
            int list[kCards];
            std::fill(list, list + kCards, -1);
            for (int n = 0; n < TUBE_NOTES; ++n)
                if (has(n)) { if (at / kCards == cardsAt_) list[at % kCards] = n; ++at; }
            const unsigned spare = spareScenes();   // these wait after the pads in use
            for (int s = 0; s < kScenes && total < kCards; ++s) if (spare >> s & 1u) list[total++] = kSpare - s;
            for (int i = 0; i < kCards; ++i)
            {
                cards_[i].store(list[i], std::memory_order_relaxed);
                nudge(kCardNote0 + i); nudge(kCardName0 + i); nudge(kCardMore0 + i);
                put(kCard0 + i, lamp(i));
            }
            const int pages = cardsAt_ | cardsLast_ << 8;
            if (cardsPages_.exchange(pages, std::memory_order_relaxed) != pages) nudge(kCardsPage);
        }
        for (int i = 0; i < kCards; ++i)
        {
            const int n = cards_[i].load(std::memory_order_relaxed);
            const uint32_t v = n <= kSpare ? stage_.demo() : n < 0 ? 0u : stage_.info(n);
            if (v != infoSeen_[i]) { infoSeen_[i] = v; nudge(kCardMore0 + i); }
        }
    }
    static std::string noteName(int n)   // 60 is C3 on the MPC
    {
        static const char* const names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        return names[n % 12] + std::to_string(n / 12 - 2);
    }
    std::string cardMore(int note) const { return copyState(stage_.info(note), wrap(padName(note), true)); }
    static std::string copyState(uint32_t v, const std::string& otherwise)   // about 12 characters fit
    {
        switch (v & 255u)
        {
            case TUBE_PAD_QUEUED:  return "Waiting";
            case TUBE_PAD_COPYING: return "Copying " + std::to_string(v >> 8) + "%";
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
        if (isDemo(p)) return kSceneNames[(p.how.in_ms / kSceneMs) % kScenes];
        std::string s = p.path;
        s = s.substr(s.find_last_of('/') + 1);
        s = s.substr(0, s.find_last_of('.'));
        return s.empty() ? std::string(" ") : s;
    }

    // ----- the status line. A code goes to formatValue, and nudging the parameter makes the MPC read the words again
    enum { kArmed = 100, kOff, kPutOn, kNothing, kNotYet, kCleared, kPickOne, kNoPads, kScenesSoon, kSure, kSceneFor };
    void say(int what) { said_ = what; sayFrames_ = rate_ * 5 / 2; ++saidCount_; }
    void showStatus(int frames)
    {
        if (sayFrames_ > 0) sayFrames_ -= frames;
        int s = (int)stage_.status();
        if (s == StageLink::Ready)
        {
            if (sayFrames_ > 0) s = said_;
            else if (pick_[0]) s = kArmed;
            else if (!getBool(kVideo)) s = kOff;
            else if (cards_[0].load(std::memory_order_relaxed) < 0) s = folder_[0] ? kNoPads : stage_.demo() >= TUBE_PAD_READY ? s : (int)kScenesSoon;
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
            case kArmed:                   return "Now hit the pads to put it on";
            case kPutOn:                   return "It's on " + noteName(saidNote_.load(std::memory_order_relaxed)) + ". Hit more pads";
            case kNothing:                 return "Nothing on that pad yet";
            case kNotYet:                  return "Not ready yet. See PADS";
            case kCleared:                 return "Pad cleared";
            case kPickOne:                 return "Tap a pad here first";
            case kSceneFor:                return "Now hit the pad for it";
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
    tube_pad pads_[TUBE_NOTES];
    char folder_[TUBE_PATH] = {};
    // a loaded project on its way to the audio thread
    std::unique_ptr<Project> staged_;
    std::atomic<uint32_t> stagedSeq_{0}, takenSeq_{0};
    std::atomic<bool> taking_{false}, fresh_{true};
    // audio thread
    bool settled_ = false;   // we have pads of our own: version 0.1's notes no longer count
    bool told_ = false, publish_ = false, relist_ = true, wasPlaying_ = false, statusSent_ = false;
    int rate_ = 44100, selected_ = -1, picked_ = -1, cardsAt_ = 0, cardsLast_ = 0;
    int said_ = 0, sayFrames_ = 0, saidCount_ = 0, saidShown_ = 0, sinceInfo_ = 0;
    int want_ = -1;   // the built-in scene tapped on the PADS page: the next pad gets it
    int modeShown_ = -1, first_ = 0, total_ = 0, slider_ = kScrollTop;   // first_: the video we asked to see on the top row
    uint32_t opened_ = ~0u;
    uint32_t viewSeq_ = 0, infoCount_ = 0, infoSeen_[kCards];
    char pick_[TUBE_PATH] = {}, incoming_[TUBE_PATH] = {};
    tube_row rows_[TUBE_ROWS] = {};
    // written by the audio thread, read for the words
    std::atomic<int> cards_[kCards];
    std::atomic<int> cardsPages_{0}, saidNote_{0}, statusShown_{0}, infoShown_{0};
};

} // namespace

MPC_PLUGIN_ENTRY(MPCTube)

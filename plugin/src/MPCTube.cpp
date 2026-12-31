// MPC Tube: hit a pad, get a picture.
//
// An instrument that makes no sound. Every note can have a video. It hands notes, pads and taps on the page to the stage, a
// separate program that finds, prepares and plays the videos (StageLink.h, ../player/src/stage.c).
//
// Who may touch what: the audio thread (process) owns the pads. The UI thread only copies them out to save a project, and
// leaves a loaded project in `staged_` for the audio thread to pick up.
#include <cmath>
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
    kRetired0,                             // 0.5 could have several videos on a pad. These five did that, and do nothing now
    kPadPlace = kRetired0 + 5,             // the selected pad: "A05 E1", on every page. On PLAY, LOOK and LAYER also its video's name in two lines, and
    kPadName, kPadNameMore, kPadInfo,      // how long it is, or how its copy is doing. (In 0.5: the names of its videos)
    // new in 0.6
    kTurn, kPress,                         // the wheel on the VIDEOS page
    kPointer,                              // what the wheel points at: 0 nothing, 1 to 8 a row, 9 and 10 the buttons above the list
    kAt,                                   // what the list shows: TUBE_AT_...
    kSpot,                                 // where the selected pad is in its bank: 0 none, 1 to 16. Lights the small grid on every page
    kUndo,
    kLow, kHigh,                           // the luma key's range, on the LAYER page
    kStepMore0,                            // a step down and a step up for each
    kStepMoreEnd = kStepMore0 + 3,
    // new in 0.6.6
    kPlay0,                                // the small play button on each pad of the PADS page
    kFilled0 = kPlay0 + kCards,            // whether that pad has a video: an empty one has no play button
    kTry = kFilled0 + kCards,              // the preview's window on every page: plays the selected pad there, or stops what plays
    // new in 0.6.7
    kHue,                                  // on the LOOK page
    kLoops,                                // on the PLAY page
    kHueStep0,                             // a step down and a step up for each
    kHueStepEnd = kHueStep0 + 3,
    kWay,                                  // forward, backwards or bounce, on the PLAY page. kReverse was its button until 0.6.6, and still works
    // new in 0.7
    kGet, kGetAddress,                     // Download from YouTube, on the VIDEOS page: opens the phone page, or closes it. And where that is
    // new in 0.8
    kSound,                                // how loud the selected pad's own sound is, on the LOOK page
    kSoundStep0,                           // a step down and a step up for it
    kSoundAll = kSoundStep0 + 2,           // how loud every video is, on the PADS page. The one sound setting that isn't the pad's
    kSoundAllStep0,                        // a step down and a step up for that
    // new in 0.8.1. Tuning: the same setting as Speed, in the units a sampler uses. The video speeds up and slows down with it
    kSemi = kSoundAllStep0 + 2,            // semitones, -24 to 24, which is the whole of Speed's 25% to 400%
    kSemiStep0,                            // a step down and a step up for it
    kFine = kSemiStep0 + 2,                // cents, -50 to 50
    kFineStep0,                            // and for that
    // new in 0.8.2
    kPadTurn = kFineStep0 + 2,             // the wheel, when the selected pad at the top right has the focus
    // new in 0.8.9
    kAllStop,                              // on the PADS page: the selected pad stops every video instead of playing one
    kCorner,                               // which corner the preview plays in: the four buttons on the preview's window
    kRandomPlay, kRandomLook,              // the dice at the top right of PLAY and of LOOK: roll that page's settings
    // new in 0.9.0
    kLoopLen,                              // Loop length, on the PLAY page: how much of the trim one time round plays
    kLoopLenStep0,                         // a step down and a step up for it
    kCount = kLoopLenStep0 + 2
};
constexpr int kEdits1 = kFit - kStart + 1, kEdits2 = kEdits1 + kBehind - kLayer + 1, kEdits3 = kEdits2 + 2, kEdits4 = kEdits3 + 3, kEdits5 = kEdits4 + 1, kEdits6 = kEdits5 + 2, kEdits = kEdits6 + 1;
constexpr int kSliders1 = 6, kSliders2 = kSliders1 + 4, kSliders3 = kSliders2 + 2, kSliders4 = kSliders3 + 2, kSliders5 = kSliders4 + 1, kSliders6 = kSliders5 + 2, kSliders = kSliders6 + 1;
constexpr int editAt(int e) { return e < kEdits1 ? kStart + e : e < kEdits2 ? kLayer + e - kEdits1 : e < kEdits3 ? kLow + e - kEdits2 : e < kEdits3 + 2 ? kHue + e - kEdits3 : e < kEdits4 ? kWay : e < kEdits5 ? kSound : e == kEdits5 ? kSemi : e == kEdits5 + 1 ? kFine : kLoopLen; }      // the settings are in seven stretches
constexpr int editOf(int i) { return i < kLayer ? i - kStart : i < kLow ? kEdits1 + i - kLayer : i < kHue ? kEdits2 + i - kLow : i < kWay ? kEdits3 + i - kHue : i == kWay ? kEdits3 + 2 : i == kSound ? kEdits4 : i == kSemi ? kEdits5 : i == kFine ? kEdits5 + 1 : kEdits6; }
constexpr int sliderAt(int s) { return s < kSliders1 ? kStart + s : s < kSliders2 ? kLayer + s - kSliders1 : s < kSliders3 ? kLow + s - kSliders2 : s < kSliders4 ? kHue + s - kSliders3 : s < kSliders5 ? kSound : s == kSliders5 ? kSemi : s == kSliders5 + 1 ? kFine : kLoopLen; }   // and so are the sliders with a step down and up
constexpr int stepAt(int b) { return b < 2 * kSliders1 ? kNudge0 + b : b < 2 * kSliders2 ? kStep0 + b - 2 * kSliders1 : b < 2 * kSliders3 ? kStepMore0 + b - 2 * kSliders2 : b < 2 * kSliders4 ? kHueStep0 + b - 2 * kSliders3 : b < 2 * kSliders5 ? kSoundStep0 + b - 2 * kSliders4 : b < 2 * kSliders5 + 2 ? kSemiStep0 + b - 2 * kSliders5 : b < 2 * kSliders5 + 4 ? kFineStep0 + b - 2 * kSliders5 - 2 : kLoopLenStep0 + b - 2 * kSliders5 - 4; }
constexpr uint32_t kKeys[5] = { 0, 0x10d030, 0x0030d8, 0x000000, 0xffffff };                 // Off, then between a screen on paper and one on film
constexpr uint32_t kBacks[3] = { 0x000000, 0xffffff, 0xff1f8f };                             // and then the MPC's own screen
const char* const kSceneNames[kScenes] = { "Night Drive", "Mirror Ball", "Levels", "Tunnel" };
const char* const kCorners[4] = { "top left", "top right", "lower left", "lower right" };   // where the preview plays
const char kDemo[] = TUBE_DEMO "neon-night.mp4";
constexpr uint32_t kSceneMs = 2000;
constexpr int kBanks = 8;            // 8 banks of 16 pads are all 128 notes. They start at pad A1's note and go round
constexpr int kFirst = 36;           // C1: pad A1 of a drum program. Set A1 changes it
constexpr int kSpare = -2;           // on the PADS page: built-in scene 0 waiting for a pad, -3 is scene 1, and so on. -1 is an empty place
constexpr int kUndos = 2 * TUBE_NOTES;   // how many pads Undo remembers. Clear all can take 128 at once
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
        hidden(mpc::choiceParam("key", "Key", { "Off", "Green", "Blue", "Black", "White", "Luma" }, 0));
        hidden(mpc::choiceParam("behind", "Behind", { "Black", "White", "Pink", "MPC" }, 3));   // the MPC's own screen: see tube_how_plain
        many(2 * (kSliders2 - kSliders1), "step", "Step ", button);
        hidden(mpc::choiceParam("take", "Video Number", { "1", "2", "3", "4" }, 0));   // from here to "videos": retired
        hidden(mpc::choiceParam("putas", "Goes In As", { "1", "2", "3", "4" }, 0));
        hidden(mpc::choiceParam("hits", "Each Hit", { "Cycle", "Velocity", "Random" }, 0));
        hidden(button("remove", "Remove Video"));
        hidden(mpc::choiceParam("videos", "Videos", { "0", "1", "2", "3", "4" }, 0));
        many(4, "takename", "Video Name ", text);
        hidden(mpc::floatParam("turn", "List Turn", 0, 1, .5f));
        hidden(button("press", "List Press"));
        hidden(mpc::choiceParam("pointer", "List Pointer", { "None", "1", "2", "3", "4", "5", "6", "7", "8", "Upper", "Lower" }, 0));
        hidden(mpc::choiceParam("at", "List Shows", { "Videos", "Drives", "Folder", "Get" }, 0));
        hidden(mpc::choiceParam("spot", "Pad Place", { "None", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" }, 0));
        hidden(button("undo", "Undo"));
        hidden(mpc::intParam("keylow", "Key Low", 0, 100, 20));
        hidden(mpc::intParam("keyhigh", "Key High", 0, 100, 100));
        for (int i = 9; i <= 12; ++i) hidden(button(("step" + std::to_string(i)).c_str(), ("Step " + std::to_string(i)).c_str()));
        many(kCards, "play", "Card Play ", button);
        many(kCards, "filled", "Card Filled ", button);
        hidden(button("try", "Preview Pad"));
        hidden(mpc::intParam("hue", "Hue", -180, 180, 0));
        hidden(mpc::intParam("loops", "Loops", 0, 99, 0));
        for (int i = 13; i <= 16; ++i) hidden(button(("nudge" + std::to_string(i)).c_str(), ("Nudge " + std::to_string(i)).c_str()));
        hidden(mpc::choiceParam("way", "Direction", { "Forward", "Backwards", "Bounce" }, 0));
        hidden(button("get", "Get Video"));
        hidden(text("getaddress", "Get Address"));
        hidden(mpc::intParam("sound", "Sound", 0, 100, 100));
        for (int i = 17; i <= 18; ++i) hidden(button(("nudge" + std::to_string(i)).c_str(), ("Nudge " + std::to_string(i)).c_str()));
        addParam(mpc::intParam("soundall", "All Sound", 0, 100, 100));
        for (int i = 19; i <= 20; ++i) hidden(button(("nudge" + std::to_string(i)).c_str(), ("Nudge " + std::to_string(i)).c_str()));
        hidden(mpc::intParam("semi", "Semi", -24, 24, 0));
        for (int i = 21; i <= 22; ++i) hidden(button(("nudge" + std::to_string(i)).c_str(), ("Nudge " + std::to_string(i)).c_str()));
        hidden(mpc::intParam("fine", "Fine", -50, 50, 0));
        for (int i = 23; i <= 24; ++i) hidden(button(("nudge" + std::to_string(i)).c_str(), ("Nudge " + std::to_string(i)).c_str()));
        hidden(mpc::floatParam("padturn", "Pad Turn", 0, 1, .5f));
        hidden(button("allstop", "All Stop"));
        addParam(mpc::choiceParam("previewat", "Preview Corner", { "Top left", "Top right", "Lower left", "Lower right" }, TUBE_SPOT_LOW_LEFT));
        hidden(button("randomplay", "Random Play"));
        hidden(button("randomlook", "Random Look"));
        hidden(mpc::floatParam("looplen", "Loop Length", 0, 1, 1, "", 4));   // of the trim, as Start and Stop are of the whole clip
        for (int i = 25; i <= 26; ++i) hidden(button(("nudge" + std::to_string(i)).c_str(), ("Nudge " + std::to_string(i)).c_str()));
        for (tube_pad& p : pads_) p = {};
        for (uint32_t& i : infoSeen_) i = 0;
        for (auto& c : cards_) c.store(-1, std::memory_order_relaxed);
    }

    void prepare(double sampleRate, int maxBlockSize) override
    {
        rate_ = (int)sampleRate;
        timespec t;                                      // so the dice on PLAY and LOOK don't roll the same session twice
        clock_gettime(CLOCK_MONOTONIC, &t);
        seed_ ^= (uint32_t)t.tv_nsec;
        if (!seed_) seed_ = 0x9e3779b9u;                 // xorshift never starts from zero
        stage_.start();
        stage_.rate(rate_, maxBlockSize);   // after start(): that is what makes the shared block, and the stage waits for this before any sound
        if (!told_ && stage_.linked()) { told_ = true; publish_ = true; }
    }
    void parameterChanged(int i, float) override { if (i == kTouchY) touches_.fetch_add(1, std::memory_order_relaxed); }   // any thread. Counted, so a tap on the same spot is a tap too
    void reset() override { fresh_.store(true, std::memory_order_release); }   // any thread: process() does the work

    void process(mpc::ProcessContext& ctx) override   // the framework has already filled the outputs with silence
    {
        stage_.playing();
        const bool probe = stage_.probing();   // the sound probe: see renderClick
        if (probe)
        {
            const uint32_t s = stage_.soundSeq();
            if (s != soundSeen_)
            {
                soundSeen_ = s;
                timespec t;
                clock_gettime(CLOCK_MONOTONIC, &t);   // a clock page, no system call
                const uint64_t at = (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec, hit = stage_.soundHitNs();
                if (at > hit) stage_.gap((uint32_t)((at - hit) / 1000u));   // this block is the first that could play it
            }
        }
        stage_.settings((uint32_t)mode(), getInt(kAfter), getInt(kCorner));
        if (getInt(kCorner) != cornerSeen_)   // a tap on the preview's window, a knob or automation moved it
        {
            const bool first = cornerSeen_ < 0;   // the corner a project came in with is not news
            cornerSeen_ = getInt(kCorner);
            if (!first) say(kCornerSet);
        }

        // STOP always gives the MPC's screen back.
        if (wasPlaying_ && !ctx.transport.playing) stage_.clear();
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
        if (getInt(kAfter) != afterSeen_) { afterSeen_ = getInt(kAfter); if (!editing_) showEdits(); }   // it decides what a built-in scene does at its end
        followStage();
        readButtons();
        const bool listen = stage_.listening();
        if (listen && (heardFrames_ += ctx.numFrames) >= rate_ / 10) { heardFrames_ = 0; heard_ = 0; }
        for (int i = 0; i < ctx.numMidiEvents; ++i)
        {
            if (listen && heard_ < 16) { ++heard_; stage_.heard(ctx.midi[i].data); }   // 16 in a tenth of a second at most, so hits always get through
            if (ctx.midi[i].isNoteOn()) { if (probe) { clickFrom_ = ctx.midi[i].sampleOffset; clickLeft_ = clickLen_ = rate_ / 50; clickPhase_ = 0; } noteOn(ctx.midi[i].note()); }
            else if (ctx.midi[i].isAllNotesOff()) { if (!ctx.transport.playing) stage_.clear(1); }
            else if (ctx.midi[i].isNoteOff()) { if (has(ctx.midi[i].note())) stage_.off(ctx.midi[i].note()); }
        }
        stage_.play(ctx.outputs, ctx.numOutputs, ctx.numFrames, (float)getInt(kSoundAll) / 100.f);   // each pad's own level is already in the mix: this is the one over all of them
        if (probe) renderClick(ctx);
        readTouch(ctx.numFrames);
        readWheel(ctx.numFrames);
        readPadWheel(ctx.numFrames);
        readEdits(ctx.numFrames);
        putDown(ctx.numFrames);
        followTry(ctx.numFrames);
        showCards();
        showStatus(ctx.numFrames);
    }

    // The sound probe only: a short click right at the note-on, to hear that writing the outputs works at all
    // and how a sample-accurate start sits against the picture. Plain arithmetic, nothing taken and nothing made.
    void renderClick(mpc::ProcessContext& ctx)
    {
        if (clickLeft_ <= 0 || ctx.numOutputs < 1 || ctx.outputs == nullptr) return;
        for (int f = clickFrom_; f < ctx.numFrames && clickLeft_ > 0; ++f, --clickLeft_)
        {
            const float fade = (float)clickLeft_ / (float)clickLen_;
            const float v = .25f * fade * fade * std::sin(clickPhase_);
            clickPhase_ += 2.f * 3.14159265f * 880.f / (float)rate_;
            for (int ch = 0; ch < ctx.numOutputs; ++ch) ctx.outputs[ch][f] += v;
        }
        clickFrom_ = 0;
    }

    // ----- the project ----------------------------------------------------------------------
    // "TUBE", version, folder, then for each pad: note, size of `how`, `how`, path. Then the selected pad's note plus 1, and pad A1's note.
    // Sizes in front, so a later version can add settings and an older one can still read the rest. Projects from 0.5 have
    // more after that, the second to fourth video on each pad. A pad has one video now, so we leave them out.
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
            if (!pad.path[0] && pad.how.job == TUBE_JOB_VIDEO) continue;   // an All stop pad has no path, and is still a pad
            ++n;
            pads.push_back((uint8_t)note);
            put16(pads, sizeof pad.how);
            const uint8_t* h = reinterpret_cast<const uint8_t*>(&pad.how);
            pads.insert(pads.end(), h, h + sizeof pad.how);
            putText(pads, pad.path);
        }
        const char magic[4] = { 'T', 'U', 'B', 'E' };
        out.insert(out.end(), magic, magic + 4);
        put16(out, 5);   // 3: `how` carries Sound. 4: and Tune, which anything older only had as Speed's percent. 5: and a pad's job
        putText(out, folder);
        put16(out, n);
        out.insert(out.end(), pads.begin(), pads.end());
        const int chosen = waiting ? staged_->selected : selectedShown_.load(std::memory_order_relaxed);
        out.push_back((uint8_t)(chosen >= -1 ? chosen + 1 : 255));   // 255: we don't know
        out.push_back((uint8_t)(waiting ? staged_->first : a01_.load(std::memory_order_relaxed)));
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
            tube_pad& pad = p->pads[d[at++] & 127];
            pad.how = tube_how_plain();
            if (!get16(howSize) || at + howSize > size) return;
            std::memcpy(&pad.how, d + at, std::min<size_t>(howSize, sizeof pad.how));
            at += howSize;
            if (!getText(pad.path)) return;
            if (version < 3) pad.how.sound = 100;   // before 0.8 that byte was padding, and every video was silent anyway
            if (version < 4) pad.how.tune = (int16_t)tube_tune_clamp(tube_cents(std::abs(pad.how.speed) / 100.0));   // the percent it was saved with
            if (version < 5) pad.how.job = TUBE_JOB_VIDEO;   // that byte was padding before 0.8.9, and padding was always written as 0
            if (isDemo(pad) && pad.how.scene == 0) pad.how.scene = (uint8_t)(1 + (pad.how.in_ms / kSceneMs) % kScenes);   // before 0.3 the start said which scene it was
        }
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
        if (i == kGetAddress)
        {
            tube_fetch f;
            out = stage_.fetch(f) && f.address[0] ? f.address : " ";
            return true;
        }
        if (i == kWhere) { out = " "; char w[64]; if (where(w) && w[0]) out = w; return true; }
        if ((i >= kCardNote0 && i < kCardsPage) || (i >= kCardMore0 && i < kCardMore0 + kCards))
        {
            const bool more = i >= kCardMore0;
            const int note = cards_[(i - (more ? kCardMore0 : kCardNote0)) % kCards].load(std::memory_order_relaxed);
            if (!more && i < kCardName0) out = place(noteAt(getInt(kCardsPage) % kBanks, i - kCardNote0));
            else if (note <= kSpare) out = more ? copyState(stage_.demo(), "Hit a pad") : kSceneNames[kSpare - note];
            else out = note < 0 ? std::string(" ") : more ? copyState(stage_.info(note), wrap(padName(note), true)) : wrap(padName(note), false);
            return true;
        }
        if (i == kTitle)
        {
            const int note = selectedShown_.load(std::memory_order_relaxed);
            out = note < 0 ? std::string("Hit a pad to change it") : place(note) + "  " + (empty(note) ? "Empty" : shorten(padName(note), 21));
            return true;
        }
        if (i >= kPadPlace && i <= kPadInfo)
        {
            const int note = selectedShown_.load(std::memory_order_relaxed);
            if (note < 0) out = i == kPadPlace ? "No pad" : i == kPadName ? "Hit a pad to see" : i == kPadNameMore ? "and change it" : " ";
            else if (i == kPadPlace) out = place(note);
            else if (empty(note)) out = i == kPadName ? "Nothing on it yet." : i == kPadNameMore ? "Pick one on VIDEOS" : " ";
            else if (i != kPadInfo) out = wrap(padName(note), i == kPadNameMore, 24);
            else
            {
                const uint32_t s = (stage_.lengthMs(note) + 500) / 1000;
                char b[24] = " ";
                if (s) std::snprintf(b, sizeof b, "%u:%02u", s / 60, s % 60);
                out = copyState(stage_.info(note), b);
            }
            return true;
        }
        if (i == kStart || i == kStop || i == kLoopLen)
        {
            const int note = selectedShown_.load(std::memory_order_relaxed);
            const uint32_t length = stage_.lengthMs(note);
            char b[24] = "-";
            const long cs = std::lround((double)plain * (i == kLoopLen ? trimMs(note) : (double)length) / 10);
            if (length) std::snprintf(b, sizeof b, "%ld:%02ld.%02ld", cs / 6000, cs / 100 % 60, cs % 100);
            out = b;
            return true;
        }
        if (i >= kSpeed && i <= kZoom) { out = std::to_string(std::lround(plain)) + "%"; return true; }
        if (i == kLayer || i == kGroup) { const long v = std::lround(plain); out = v ? std::to_string(v) : i == kLayer ? "Auto" : "Off"; return true; }
        if (i == kHue) { const long v = std::lround(plain); out = (v > 0 ? "+" : "") + std::to_string(v) + "\u00b0"; return true; }
        if (i == kLoops) { const long v = std::lround(plain); out = v ? std::to_string(v) : std::string("Endless"); return true; }
        if (i == kAmount || i == kSoft || i == kLow || i == kHigh) { out = std::to_string(std::lround(plain)) + "%"; return true; }
        if (i == kSound || i == kSoundAll) { const long v = std::lround(plain); out = v ? std::to_string(v) + "%" : "Off"; return true; }
        if (i == kSemi || i == kFine) { const long v = std::lround(plain); out = (v > 0 ? "+" : "") + std::to_string(v); return true; }
        if (i == kCardsPage) { out = std::string("Bank ") + (char)('A' + std::max(0, (int)std::lround(plain)) % kBanks); return true; }
        return false;
    }

private:
    int heard_ = 0, heardFrames_ = 0;   // MIDI messages passed to the log lately
    uint32_t soundSeen_ = 0;            // the sound probe
    int clickLeft_ = 0, clickLen_ = 1, clickFrom_ = 0;
    float clickPhase_ = 0;
    struct Project { char folder[TUBE_PATH]; tube_pad pads[TUBE_NOTES]; int selected /* -1 none, -2 the project doesn't say */, first /* pad A1's note */; Project() { std::memset(static_cast<void*>(this), 0, sizeof *this); selected = -2; first = kFirst; } };

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "MPC Tube";
        i.vendor = "Slow Ops";
        i.uniqueId = MPC_FOURCC('S', 'M', 't', 'b');
        i.version = 700;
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
    struct Before { uint32_t step; int note; tube_pad pad; };
    bool has(int note) const { return pads_[note].path[0] != 0; }   // a video
    bool stops(int note) const { return pads_[note].how.job == TUBE_JOB_STOP; }   // an All stop pad, which holds no video
    bool filled(int note) const { return has(note) || stops(note); }              // something is on it, either way
    static bool isDemo(const tube_pad& p) { return std::strncmp(p.path, TUBE_DEMO, sizeof TUBE_DEMO - 1) == 0; }
    void clearPad(int note) { if (filled(note)) setPad(note, tube_pad{}); }
    void setPad(int note, const tube_pad& p)
    {
        settled_ = true;
        change(&pads_[note], &p, sizeof p);
        stage_.pad(note, p);
        relist_ = true;
    }
    // Undo: what a pad had before it was filled, replaced, pasted on, reset or cleared. Moving a slider isn't remembered.
    void remember(int note, bool more = false)   // more: one step together with the last one
    {
        Before& b = before_[befores_++ % kUndos];
        if (!more) ++step_;
        b.step = step_; b.note = note; b.pad = pads_[note];
        undos_ = std::min(undos_ + 1, kUndos);
    }
    void undo()
    {
        if (!undos_) { say(kNoUndo); return; }
        const uint32_t step = before_[(befores_ - 1) % kUndos].step;
        int pads = 0, note = 0;
        for (; undos_ > 0 && before_[(befores_ - 1) % kUndos].step == step; --undos_, ++pads)
        {
            const Before& b = before_[--befores_ % kUndos];
            note = b.note;
            setPad(note, b.pad);
        }
        want_ = -1;
        if (pick_[0]) letGo();
        if (pads == 1) select(note);
        saidNote_.store(note, std::memory_order_relaxed);
        say(pads == 1 ? kUndone : kUndoneAll);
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
                editing_ = false;
                change(pads_, staged_->pads, sizeof pads_);
                change(folder_, staged_->folder, sizeof folder_);
                takenSeq_.store(s, std::memory_order_release);
                publish_ = relist_ = settled_ = true;
                selected_ = staged_->selected;
                undos_ = 0;
                want_ = -1; sayFrames_ = 0;   // whatever was tapped belonged to the other project
                pointing_ = false;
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
        put(kForget, 0); put(kClear, 0); put(kChange, 0); put(kUp, 0); put(kUse, 0); put(kGet, 0); put(kPrev, 0); put(kNext, 0); put(kCardsPrev, 0); put(kCardsNext, 0);
        for (int i = 0; i < TUBE_ROWS; ++i) put(kRow0 + i, rowLit(i));
        cardsAt_ = getInt(kCardsPage) % kBanks;   // the project remembers the bank
        if (getInt(kCardsPage) < 2 * kBanks)      // it's from version 0.3.1 or older (we save 16 to 23), or new: open where the pads are
            for (int p = TUBE_NOTES; p-- > 0;) if (filled(noteAt(0, p))) cardsAt_ = p / kCards;
        int lit = -1;   // the pad or scene that was selected. The project remembers its place in the bank
        for (int i = 0; i < kCards; ++i) if (getBool(kCard0 + i)) lit = i;
        relist_ = true;
        showCards();
        const int there = lit < 0 ? -1 : cards_[lit].load(std::memory_order_relaxed);
        if (there >= 0 && selected_ == -2) selected_ = there;   // from before 0.3
        else if (there <= kSpare) want_ = kSpare - there;
        if (selected_ < 0) selected_ = -1;   // an empty pad can be selected too: Paste fills it
        for (int i = 0; i < kCards; ++i) put(kCard0 + i, lamp(i));
        modeShown_ = mode();
        put(kShow0, modeShown_ == TUBE_VIDEO_FULL); put(kShow0 + 1, modeShown_ == TUBE_VIDEO_PREVIEW); put(kShow0 + 2, modeShown_ == TUBE_VIDEO_OFF);
        cornerSeen_ = -1;   // the project's own corner, whatever it is, is not news
        for (int i = kNudge0; i <= kSetA1; ++i) put(i, 0);
        for (int i = kStep0; i <= kStepEnd; ++i) put(i, 0);
        put(kUndo, 0);
        put(kRandomPlay, 0); put(kRandomLook, 0);
        for (int i = kStepMore0; i <= kStepMoreEnd; ++i) put(i, 0);
        trying_ = -1; tryFrames_ = 0;
        for (int i = 0; i < kCards; ++i) put(kPlay0 + i, 0);
        put(kTry, 0);
        for (int i = kHueStep0; i <= kHueStepEnd; ++i) put(i, 0);
        put(kPress, 0); turnSeen_ = get(kTurn); turned_ = 0;
        padSeen_ = get(kPadTurn); padTurned_ = 0;
        showPointer();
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
        if (first != first_) { first_ = first; stage_.tap(TUBE_SCROLL, first); pointAway(); }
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
            if (first != first_) { slideTo(first); stage_.tap(TUBE_SCROLL, first); pointAway(); }
        }
        else if (touching_ && (touchIdle_ += frames) > rate_ * 3 / 20)
        {
            touching_ = false;
            const int row = (int)(touchFrom_ / kRowPx);
            if (!dragged_ && row >= 0 && row < TUBE_ROWS && touchFrom_ - row * kRowPx <= kRowHeight)
            {
                stage_.tap(TUBE_ROW, row);
                pointAway();
                pointAt_ = std::max(0, std::min(total_ - 1, first_ + row));   // the wheel goes on from there
            }
        }
    }

    // The wheel moves a pointer through the list, and past its top to the page's buttons. A push does what a tap there does.
    // pointAt_: 0 and up is a video or folder, -1 is the button just above the list, -2 the one above that.
    // It stays out of sight until the wheel turns, and goes away again when a finger takes over.
    int shownAt() const { return at_ == TUBE_AT_VIDEOS && getting_.open ? (int)TUBE_AT_GET : at_; }
    int buttonsAbove() const { return shownAt() == TUBE_AT_FOLDER || shownAt() == TUBE_AT_VIDEOS ? 2 : 1; }   // Use this folder and Cancel, or Change folder and Download from YouTube, or only Cancel or Done
    bool pointInView() const { return pointAt_ < 0 || (pointAt_ >= first_ && pointAt_ < first_ + TUBE_ROWS); }
    void showPointer() { put(kPointer, !pointing_ || !pointInView() ? 0 : pointAt_ < 0 ? 1 + TUBE_ROWS + buttonsAbove() + pointAt_ : 1 + pointAt_ - first_); }
    void pointAway() { pointing_ = false; showPointer(); }
    void pointTo(int at)
    {
        pointing_ = true;
        pointAt_ = std::max(-buttonsAbove(), std::min(total_ - 1, at));
        if (!pointInView()) { slideTo(pointAt_ < first_ ? pointAt_ : pointAt_ - TUBE_ROWS + 1); stage_.tap(TUBE_SCROLL, first_); }
        showPointer();
    }
    void readWheel(int frames)
    {
        // The MPC adds a hundredth for each click to the value it last read. We count from where we saw it last, and bring
        // it back to the middle once the wheel rests: doing that while it turns could lose a click.
        const float at = get(kTurn);
        if (at != turnSeen_)
        {
            turned_ += (at - turnSeen_) * 100;
            turnSeen_ = at;
            turnIdle_ = 0;
            const int by = (int)std::lround(turned_);
            turned_ -= (float)by;
            if (by && !pointing_) pointTo(pointInView() ? pointAt_ : first_);   // the first click shows where it is
            else if (by) pointTo(pointAt_ + by);
        }
        else if (at != .5f) turnIdle_ += frames;
        if (at != .5f && (turnIdle_ > rate_ / 4 || at < .1f || at > .9f)) { set(kTurn, .5f); notifyHostParameterChanged(kTurn); turnSeen_ = .5f; turned_ = 0; }
        if (!tapped(kPress)) return;
        if (!pointing_) pointTo(pointInView() ? pointAt_ : first_);
        else if (pointAt_ >= 0) stage_.tap(TUBE_ROW, pointAt_ - first_);
        else if (shownAt() == TUBE_AT_GET || (shownAt() == TUBE_AT_VIDEOS && pointAt_ == -1)) getVideo();
        else stage_.tap(shownAt() == TUBE_AT_FOLDER && pointAt_ == -2 ? TUBE_USE : TUBE_BROWSE);
    }
    void turn(int by) { slideTo(std::max(0, first_ + by)); stage_.tap(TUBE_SCROLL, first_); }

    /* The wheel again, when the selected pad at the top right has the focus instead of the list. It is on every page, so
     * this is how you get from one pad's settings to another's without going back to PADS. It steps one pad at a time in
     * the order the pads are laid out, over empty ones as well. Until 0.8.7 it only stopped on pads that had something
     * on them, which looked broken more often than it helped: from the last filled pad the wheel did nothing at all,
     * and there was no way to wheel to an empty pad to put a video on it, which is the thing you most want it for. */
    void readPadWheel(int frames)
    {
        const float at = get(kPadTurn);
        if (at != padSeen_)
        {
            padTurned_ += (at - padSeen_) * 100;
            padSeen_ = at;
            padIdle_ = 0;
            const int by = (int)std::lround(padTurned_);
            padTurned_ -= (float)by;
            if (by) wheelPad(by > 0 ? 1 : -1, by > 0 ? by : -by);
        }
        else if (at != .5f) padIdle_ += frames;
        if (at != .5f && (padIdle_ > rate_ / 4 || at < .1f || at > .9f)) { set(kPadTurn, .5f); notifyHostParameterChanged(kPadTurn); padSeen_ = .5f; padTurned_ = 0; }
    }
    void wheelPad(int way, int clicks)   // `clicks` pads along, or as far as there are
    {
        // From nothing selected, one click the usual way lands on A01, and one the other way on the very last pad.
        int at = selected_ < 0 ? (way > 0 ? -1 : TUBE_NOTES) : padOf(selected_);
        at += way * clicks;
        if (at < 0) at = 0;
        if (at >= TUBE_NOTES) at = TUBE_NOTES - 1;   // the ends hold rather than wrap: a wheel has no end to tell you
        select(noteAt(0, at));
    }

    void followStage()   // the list changed, or a video was picked
    {
        const uint32_t s = stage_.viewSeq();
        if (s == viewSeq_ || (s & 1u) != 0) return;
        uint32_t browsing = 0, first = 0, total = 0, opened = 0, jumped = 0;
        int32_t picked = -1, start = 0;
        if (!stage_.view(&tube_view::first, first) || !stage_.view(&tube_view::total, total) || !stage_.view(&tube_view::opened, opened) || !stage_.view(&tube_view::jumped, jumped)) return;
        if (!row(rows_) || !stage_.view(&tube_view::browsing, browsing) || !stage_.view(&tube_view::picked, picked) || !stage_.view(&tube_view::start, start) || !stage_.view(&tube_view::pick, pick_) || !stage_.view(&tube_view::folder, incoming_)) return;
        if (stage_.viewSeq() != s) return;   // changed under our hands: next block
        viewSeq_ = s;
        picked_ = picked;
        if (std::strcmp(armed_, pick_) != 0)   // another video was tapped. The selected pad gets it. With none selected it waits for one
        {
            std::memcpy(armed_, pick_, sizeof armed_);
            placed_ = false;
            pickLeft_ = pick_[0] ? rate_ * 20 : 0;
            if (pick_[0] && selected_ >= 0)
            {
                saidNote_.store(selected_, std::memory_order_relaxed);
                if (std::strcmp(pads_[selected_].path, pick_) == 0) say(kHasIt);
                else { putVideo(selected_); say(kPutInstead); }
                letGo();
            }
        }
        at_ = (int)browsing;
        put(kBrowsing, browsing != 0); put(kAt, shownAt());
        if (opened != opened_ || (int)total != total_)
        {
            total_ = (int)total;
            if (opened != opened_) pointAt_ = start < 0 ? -buttonsAbove() : start;
            pointAt_ = std::max(-buttonsAbove(), std::min(total_ - 1, pointAt_));
            opened_ = opened;
            slideTo((int)first); put(kScrolls, lastFirst() > 0);
            showPointer();
            shown_ = 0;
        }
        if (jumped != jumped_) { jumped_ = jumped; pointing_ = false; pointAt_ = start; slideTo((int)first); showPointer(); }
        if (at_ == TUBE_AT_VIDEOS && mine_ && shown_ != mine_) { shown_ = mine_; stage_.tap(TUBE_SHOW, selected_); }
        for (int i = 0; i < TUBE_ROWS; ++i)
        {
            put(kRowKind0 + i, (int)rows_[i].kind);
            put(kRow0 + i, rowLit(i));
            nudge(kRowName0 + i);
            nudge(kRowLength0 + i);
        }
        nudge(kWhere); nudge(kPage);
        if (incoming_[0] && std::strcmp(incoming_, folder_) != 0) { change(folder_, incoming_, sizeof folder_); stage_.folder(folder_); want_ = -1; relist_ = true; }
    }

    // Download from YouTube. The phone page and the downloads are the stage's work: we show how they're doing
    void getVideo()
    {
        if (!getting_.open && !folder_[0]) { say(kFolderFirst); return; }
        stage_.tap(TUBE_GET);
    }
    void followGet()
    {
        const uint32_t s = stage_.fetchSeq();
        tube_fetch now;
        if (s != fetchSeen_ && (s & 1u) == 0 && stage_.fetch(now))
        {
            fetchSeen_ = s;
            const bool turned = now.open != getting_.open, over = now.state >= TUBE_FETCH_DONE && (now.state != getting_.state || std::strcmp(now.say, getting_.say) != 0);
            getting_ = now;
            if (turned)
            {
                nudge(kGetAddress);
                pointAt_ = std::max(-buttonsAbove(), pointAt_);
                showPointer();
            }
            if (over && now.say[0]) { change(&got_, &now, sizeof now); say(kGot); sayFrames_ = rate_ * 6; }
            else if (statusShown_.load(std::memory_order_relaxed) == kGetting) statusSent_ = false;
        }
        put(kAt, shownAt());
    }

    void readButtons()
    {
        followGet();
        if (tapped(kGet)) getVideo();
        const bool browsing = getBool(kBrowsing);
        for (int i = 0; i < TUBE_ROWS; ++i) if (tapped(kRow0 + i, rowLit(i))) stage_.tap(TUBE_ROW, i);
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
                    select(-1);
                    for (int k = 0; k < kCards; ++k) put(kCard0 + k, lamp(k));
                }
                else putHere(noteAt(cardsAt_, i));
            }
        for (int i = 0; i < kCards; ++i) if (tapped(kPlay0 + i, playLamp(i))) tryOut(cards_[i].load(std::memory_order_relaxed));
        if (tapped(kTry, trying_ >= 0))
        {
            if (trying_ >= 0) tryOut(trying_);
            else if (stage_.busy() && !wasPlaying_) stage_.clear();   // a pad you hit is playing there: a tap stops that too
            else if (selected_ < 0 || !has(selected_)) say(selected_ < 0 ? kPickFirst : stops(selected_) ? kStopPad : kNothing);
            else tryOut(selected_);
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
            if (selected_ < 0) say(kPickOne);
            else if (!filled(selected_)) say(kNothing);
            else { remember(selected_); clearPad(selected_); say(kCleared); if (spareScenes()) select(-1); }   // it stays selected, ready for Paste, unless a scene waits there now
        }
        // All stop: the selected pad stops every video instead of playing one. The button is lit while that pad is one,
        // and tapping it then empties the pad again. A pad with a video keeps it: Clear first, so nothing is lost by a tap.
        if (tapped(kAllStop, allStopShown_))
        {
            const bool was = selected_ >= 0 && stops(selected_);
            if (selected_ < 0) say(kPickOne);
            else if (has(selected_)) say(kClearFirst);
            else
            {
                remember(selected_);
                tube_pad p = {};
                if (!was) { p.how = tube_how_plain(); p.how.job = TUBE_JOB_STOP; }
                setPad(selected_, p);
                saidNote_.store(selected_, std::memory_order_relaxed);
                say(was ? kCleared : kAllStopSet);
            }
            showAllStop();
        }
        if (tapped(kUndo)) undo();
        if (tapped(kForget) && used_ > 0)
        {
            if (said_ != kSure || sayFrames_ <= 0) { say(kSure); return; }
            sayFrames_ = 0;
            bool more = false;
            for (int n = 0; n < TUBE_NOTES; ++n) if (filled(n)) { remember(n, more); more = true; clearPad(n); }
            say(kClearedAll);
            if (pick_[0]) stage_.tap(TUBE_UNPICK);
            want_ = -1;
            select(-1);
        }
    }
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
    // Speed and the tuning are one setting. `tune` is the cents that play; `speed` is the same thing as a percent, kept
    // in step so the Speed slider, old projects and the direction's sign all still work.
    // The rest, -50 to 50, is the fine part. Exactly half a semitone stays with the semitone below it, so moving Fine to
    // its top does not jump the reading to the next semitone and -50.
    static int semiOf(int cents) { return (cents + (cents > 0 ? 49 : cents < 0 ? -49 : 0)) / 100; }
    static void tuneTo(tube_how& h, int cents)
    {
        h.tune = (int16_t)tube_tune_clamp(cents);
        h.speed = (int16_t)((h.speed < 0 ? -1 : 1) * tube_percent(h.tune));
    }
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
            const double trim = (h.out_ms ? (double)h.out_ms : (double)length) - h.in_ms;
            putEdit(kLoopLen, trim > 0 && h.loop_ms ? std::min(1.f, (float)(h.loop_ms / trim)) : 1.f);
        }
        putEdit(kSpeed, (float)std::abs(h.speed));
        { const int semi = semiOf(h.tune); putEdit(kSemi, (float)semi); putEdit(kFine, (float)(h.tune - semi * 100)); }
        putEdit(kColor, h.look.color); putEdit(kDark, h.look.dark); putEdit(kZoom, h.look.zoom);
        putEdit(kPosX, h.look.pos_x); putEdit(kPosY, (float)-h.look.pos_y);
        putEdit(kLayer, h.layer); putEdit(kGroup, h.group); putEdit(kAmount, h.look.key_amount); putEdit(kSoft, h.look.key_soft);
        putEdit(kLow, h.look.key_low); putEdit(kHigh, h.look.key_high); putEdit(kHue, h.hue); putEdit(kLoops, h.loops); putEdit(kSound, h.sound); putEdit(kWay, h.bounce ? 2.f : h.speed < 0 ? 1.f : 0.f);
        int key = 0, behind = h.look.behind == BEHIND_MPC ? 3 : 0;
        for (int k = 1; k < 5; ++k) if (h.look.key == KEY_COLOR && h.look.key_rgb == kKeys[k]) key = k;
        if (h.look.key == KEY_LUMA) key = 5;
        for (int b = 0; b < 3; ++b) if (h.look.behind != BEHIND_MPC && h.look.behind_rgb == kBacks[b]) behind = b;
        putEdit(kKey, (float)key); putEdit(kBehind, (float)behind);
        const int after = tube_after(h.style, getInt(kAfter));
        putEdit(kStyle, h.style == TUBE_STYLE_HELD ? 3.f : after == TUBE_AFTER_LOOP ? 1.f : after == TUBE_AFTER_HOLD ? 2.f : 0.f);
        putEdit(kReverse, h.speed < 0 && !h.bounce); putEdit(kFlipX, h.look.flip_x); putEdit(kFlipY, h.look.flip_y);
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
            case kLoopLen:
                // How long one time round is, counted back from the stop, so a shorter one starts the loop later. All
                // of the trim is kept as 0: the trim can be moved afterwards and the loop still fills it.
                if (length > 0)
                {
                    const double trim = std::max(frame, end - h.in_ms), want = (double)v * trim;
                    h.loop_ms = want >= trim - frame / 2 ? 0u : (uint32_t)std::lround(std::max(want, frame));
                }
                return TUBE_STILL_LOOP;
            case kSpeed: tuneTo(h, tube_cents((double)near(v, 100, 4) / 100.0)); return TUBE_STILL_NO;
            case kSemi: tuneTo(h, (int)std::lround(v) * 100 + (h.tune - semiOf(h.tune) * 100)); return TUBE_STILL_NO;
            case kFine: tuneTo(h, semiOf(h.tune) * 100 + (int)std::lround(v)); return TUBE_STILL_NO;
            case kReverse: h.speed = (int16_t)(v >= .5f ? -std::abs(h.speed) : std::abs(h.speed)); h.bounce = 0; return TUBE_STILL_NO;
            case kWay: { const int w = (int)std::lround(v); h.speed = (int16_t)(w == 1 ? -std::abs(h.speed) : std::abs(h.speed)); h.bounce = w == 2; return TUBE_STILL_NO; }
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
            case kKey: { const int k = (int)std::lround(v); h.look.key = k == 5 ? KEY_LUMA : k > 0 ? KEY_COLOR : KEY_OFF;
                if (h.look.key == KEY_COLOR) h.look.key_rgb = kKeys[k];
                if (h.look.key == KEY_LUMA && !h.look.key_low && !h.look.key_high) { h.look.key_low = 20; h.look.key_high = 100; }   // a pad from before 0.6.5
                break;
            }
            case kLow: h.look.key_low = (uint8_t)std::lround(v); break;
            case kHigh: h.look.key_high = (uint8_t)std::lround(v); break;
            case kLoops: h.loops = (uint8_t)std::lround(v); return TUBE_STILL_NO;
            case kHue: h.hue = (int16_t)near(v, 0, 4); break;
            case kSound: h.sound = (uint8_t)std::lround(v); return TUBE_STILL_NO;
            case kBehind: { const int b = (int)std::lround(v); h.look.behind = b == 3 ? BEHIND_MPC : BEHIND_COLOR; if (b < 3) h.look.behind_rgb = kBacks[b]; break; }
            case kFit: h.look.fit = v >= .5f ? FIT_WHOLE : FIT_FILL; break;
        }
        return TUBE_STILL_MIDDLE;
    }
    // The dice at the top right of PLAY and of LOOK: every setting on that page at once. The ranges are the ones worth
    // landing on rather than the whole of each slider, so a roll is always something you can watch: Speed stays within
    // an octave either way, Zoom goes to 250%, and the trim keeps at least half of what is left of the clip.
    uint32_t roll()   // xorshift: no allocating, no clock, no syscall
    {
        seed_ ^= seed_ << 13; seed_ ^= seed_ >> 17; seed_ ^= seed_ << 5;
        return seed_;
    }
    int pick(int low, int high) { return low + (int)(roll() % (uint32_t)(high - low + 1)); }   // both ends can come up
    void rollPlay(tube_how& h)
    {
        h.style = (uint8_t)pick(TUBE_STYLE_ONCE, TUBE_STYLE_HELD);
        h.loops = (uint8_t)pick(0, 8);                 // 0 is Endless
        tuneTo(h, pick(-1200, 1200));                  // Speed, which is half to double
        const int way = pick(0, 2);                    // Forward, Backwards, Bounce
        h.speed = (int16_t)(way == 1 ? -std::abs(h.speed) : std::abs(h.speed));
        h.bounce = (uint8_t)(way == 2);
        const double length = stage_.lengthMs(selected_), frame = std::max(1.0, stage_.frameMs(selected_));
        if (length <= 0) return;                       // its copy isn't ready, so we don't know where in it to start
        const double in = length * pick(0, 50) / 100.0;
        h.in_ms = (uint32_t)in;
        const double out = in + (length - in) * (50 + pick(0, 50)) / 100.0;
        h.out_ms = out >= length - frame / 2 || out < in + frame ? 0u : (uint32_t)out;   // 0 is the end
        // and how much of what is left one time round plays: often all of it, otherwise a half or more, so a loop
        // that starts late still has something to show
        const double trim = (h.out_ms ? (double)h.out_ms : length) - in;
        h.loop_ms = pick(0, 1) ? 0u : (uint32_t)std::max(frame, trim * pick(50, 95) / 100.0);
    }
    void rollLook(tube_how& h)
    {
        h.look.fit = (uint8_t)(pick(0, 1) ? FIT_WHOLE : FIT_FILL);
        h.look.flip_x = (uint8_t)pick(0, 1);
        h.look.flip_y = (uint8_t)pick(0, 1);
        h.look.invert = (uint8_t)(pick(0, 3) == 0);    // a strong one: now and then, not half the time
        h.look.color = (uint8_t)pick(0, 200);
        h.hue = (int16_t)pick(-180, 180);
        h.look.dark = (uint8_t)pick(0, 100);
        h.look.zoom = (uint16_t)pick(100, 250);
        h.look.pos_x = (int8_t)pick(-100, 100);
        h.look.pos_y = (int8_t)pick(-100, 100);
    }
    static void takeSettings(tube_how& to, const tube_how& from, bool range)   // everything but which built-in scene it is
    {
        const uint8_t scene = to.scene;
        const uint32_t in = to.in_ms, out = to.out_ms;
        to = from;
        to.scene = scene;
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
            if (!tapped(stepAt(i)) || !some) continue;
            const int slider = sliderAt(i / 2), by = i % 2 ? 1 : -1;
            const double length = stage_.lengthMs(selected_), frame = stage_.frameMs(selected_);
            if (slider <= kStop)
            {
                if (length <= 0 || frame <= 0) continue;
                const double at = slider == kStart ? how.in_ms : how.out_ms ? (double)how.out_ms : length;
                still = applyEdit(how, slider, (float)(std::max(0.0, (std::round(at / frame) + by) * frame) / length));
            }
            else if (slider == kLoopLen)   // one picture longer or shorter, which moves where the loop starts
            {
                if (length <= 0 || frame <= 0) continue;
                const double trim = std::max(frame, (how.out_ms ? (double)how.out_ms : length) - how.in_ms);
                const double at = how.loop_ms ? std::min((double)how.loop_ms, trim) : trim;
                still = applyEdit(how, slider, (float)(std::max(frame, (std::round(at / frame) + by) * frame) / trim));
            }
            else if (slider == kLayer || slider == kGroup || slider == kLoops || slider == kSemi)
            {
                const int was = slider == kLayer ? how.layer : slider == kGroup ? how.group : slider == kSemi ? semiOf(how.tune) : how.loops;
                const int low = slider == kSemi ? -24 : 0, high = slider == kLayer ? 9 : slider == kGroup ? 32 : slider == kSemi ? 24 : 99;
                applyEdit(how, slider, (float)std::min(high, std::max(low, was + by)));
            }
            else
            {
                const int was = slider == kAmount ? how.look.key_amount : slider == kSoft ? how.look.key_soft : slider == kLow ? how.look.key_low : slider == kHigh ? how.look.key_high : slider == kHue ? how.hue : slider == kSound ? how.sound : slider == kFine ? how.tune - semiOf(how.tune) * 100 : slider == kSpeed ? std::abs(how.speed) : slider == kColor ? how.look.color : slider == kDark ? how.look.dark : how.look.zoom;
                const int low = slider == kSpeed ? 25 : slider == kZoom ? 100 : slider == kHue ? -180 : slider == kFine ? -50 : 0, high = slider == kHue ? 180 : slider == kSpeed || slider == kZoom ? 400 : slider == kColor ? 200 : slider == kFine ? 50 : 100;
                still = applyEdit(how, slider, (float)std::min(high, std::max(low, was + 5 * by)));
            }
            changed = buttons = true;
        }
        for (int i = 0; i < 2; ++i)   // All Sound belongs to no pad, so its two buttons move it on their own
            if (tapped(kSoundAllStep0 + i)) put(kSoundAll, std::min(100, std::max(0, getInt(kSoundAll) + (i ? 5 : -5))));
        if (tapped(kCenter) && some) { how.look.pos_x = how.look.pos_y = 0; still = TUBE_STILL_MIDDLE; changed = buttons = true; }
        {   // the dice on PLAY and on LOOK. Undo puts the pad back, settings and all
            const bool play = tapped(kRandomPlay), look = tapped(kRandomLook);
            if (play || look)
            {
                if (!some) say(selected_ < 0 ? kPickFirst : stops(selected_) ? kStopPad : kNothing);
                else
                {
                    remember(selected_);
                    if (play) rollPlay(how); else rollLook(how);
                    still = play ? TUBE_STILL_START : TUBE_STILL_MIDDLE;
                    changed = buttons = true;
                    say(kRolled);
                }
            }
        }
        if (tapped(kCopy))
        {
            if (some) { copied_ = how; std::memcpy(copiedPath_, pads_[selected_].path, sizeof copiedPath_); say(kCopied); }
            else say(selected_ < 0 ? kPickFirst : stops(selected_) ? kStopPad : kNothing);
        }
        if (tapped(kPaste))
        {
            if (!copiedPath_[0]) say(kCopyFirst);
            else if (selected_ < 0) say(kPickFirst);
            else if (stops(selected_)) say(kClearFirst);   // it would lose the All stop pad, and that is never a tap's job
            else if (!some)   // an empty pad gets the video too
            {
                tube_pad p = {};
                p.how = copied_;
                std::memcpy(p.path, copiedPath_, sizeof p.path);
                remember(selected_);
                setPad(selected_, p);
                want_ = -1;
                saidNote_.store(selected_, std::memory_order_relaxed);
                say(kPastedAll);
            }
            else   // start and stop only make sense in the same video
            {
                remember(selected_);
                takeSettings(how, copied_, std::strcmp(copiedPath_, pads_[selected_].path) == 0 && how.scene == copied_.scene);
                still = TUBE_STILL_MIDDLE; changed = buttons = true; say(kPasted);
            }
        }
        if (tapped(kReset))
        {
            if (!some) say(selected_ < 0 ? kPickFirst : stops(selected_) ? kStopPad : kNothing);
            else if (said_ != kSureReset || sayFrames_ <= 0) say(kSureReset);
            else
            {
                sayFrames_ = 0;
                remember(selected_);
                takeSettings(how, how.scene ? demoPad(how.scene - 1).how : tube_how_plain(), true);
                still = TUBE_STILL_MIDDLE; changed = buttons = true;
            }
        }
        if (changed)
        {
            setHow(how);
            if (still != TUBE_STILL_NO) stage_.tap(TUBE_PEEK, selected_ | still << 16 | (wasPlaying_ ? 0 : TUBE_TAKE_OVER));   // while a sequence runs, the show goes on
            editing_ = true; editIdle_ = 0;
        }
        if (buttons || (editing_ && (editIdle_ += frames) > rate_ * 3 / 10)) { editing_ = false; showEdits(); }   // where it really ended up
        else if (some && !editing_ && lengthSeen_ != stage_.lengthMs(selected_)) { showEdits(); redraw(kStart); redraw(kStop); redraw(kLoopLen); }   // its copy is ready: now we know how long it is
    }

    void putVideo(int note)   // the one that was tapped. It keeps the pad's look, and has its own start and stop: the ones it had on this pad before, if it was there
    {
        tube_pad p = pads_[note];
        if (!has(note)) p.how = tube_how_plain();
        p.how.in_ms = p.how.out_ms = 0;
        p.how.scene = 0;
        std::memcpy(p.path, pick_, sizeof p.path);
        for (int i = 1; i <= undos_; ++i)
        {
            const Before& b = before_[(befores_ - (uint32_t)i) % kUndos];
            if (b.note != note || std::strcmp(b.pad.path, pick_) != 0) continue;
            p.how.in_ms = b.pad.how.in_ms; p.how.out_ms = b.pad.how.out_ms;
            break;
        }
        remember(note);
        setPad(note, p);
        select(note);
    }
    bool rowLit(int i) const { return picked_ == i || (at_ == TUBE_AT_VIDEOS && mine_ && rows_[i].id == mine_); }   // the selected pad's video, or one that waits for a pad
    void letGo() { pickLeft_ = 0; placed_ = true; stage_.tap(TUBE_UNPICK); }
    void putDown(int frames)   // a video that was tapped stops waiting for pads: a few seconds after the last one, or a while without any
    {
        if (pickLeft_ <= 0) return;
        if (!pick_[0]) { pickLeft_ = 0; return; }
        if ((pickLeft_ -= frames) <= 0) letGo();
    }

    bool settingA1() const { return said_ == kHitA1 && sayFrames_ > 0; }
    void noteOn(int note)
    {
        if (settingA1() && !wasPlaying_)
        {
            // the page stays as it is, and the notes move: what's on A01 now plays from the pad you hit
            const int by = (note - a01_.load(std::memory_order_relaxed) + TUBE_NOTES) % TUBE_NOTES;
            if (by)
            {
                for (int n = 0; n < TUBE_NOTES; ++n) moved_[(n + by) % TUBE_NOTES] = pads_[n];
                stage_.clear();
                change(pads_, moved_, sizeof pads_);
                for (Before& b : before_) b.note = (b.note + by) % TUBE_NOTES;
                a01_.store(note, std::memory_order_relaxed);
                if (selected_ >= 0) selected_ = (selected_ + by) % TUBE_NOTES;
                settled_ = true;
                publishAll();
            }
            bank(0);
            relist_ = true;
            saidNote_.store(note, std::memory_order_relaxed);
            say(kA1Set);
            return;
        }
        // An All stop pad gives the MPC's screen back, like pressing STOP. It holds no video, and nothing can land on it
        // by accident: a tapped video goes to the next pad instead, and Clear is how you take it off again.
        if (stops(note))
        {
            stage_.clear();
            if (!wasPlaying_ || selected_ < 0) select(note);
            if (!wasPlaying_) say(kAllStopped);   // a sequence hitting it every bar leaves the page alone
            return;
        }
        // Putting the video that was tapped in the list on a pad. One tap replaces the video of one pad at most: the first one
        // you hit. After that only empty pads take it, and a hit on any other just plays, because by then you're playing.
        // A pad that has it already plays it. While a sequence plays, a pad with a video keeps what it has: those notes may
        // not come from your fingers.
        const bool other = pick_[0] && std::strcmp(pads_[note].path, pick_) != 0;
        if (other && has(note) && placed_) letGo();
        else if (other && !(wasPlaying_ && has(note)))
        {
            const bool instead = has(note);
            placed_ = true;
            pickLeft_ = rate_ * 4;
            putVideo(note);
            saidNote_.store(note, std::memory_order_relaxed);
            say(instead ? kPutInstead : kPutOn);
            if (instead) letGo();
            return;
        }
        const unsigned spare = want_ >= 0 || !has(note) ? spareScenes() : 0u;
        const bool chosen = want_ >= 0 && (spare >> want_ & 1u);
        if (chosen || !has(note))
        {
            int scene = chosen ? want_ : 0;
            if (!spare) { sayEmpty(); if (!wasPlaying_) select(note); return; }
            for (int i = 0; i < kCards && !chosen; ++i)   // the scene the page shows on this pad, or the next one
                if (noteAt(cardsAt_, i) == note && cards_[i].load(std::memory_order_relaxed) <= kSpare) scene = kSpare - cards_[i].load(std::memory_order_relaxed);
            if (!(spare >> scene & 1u)) scene = 0;
            while (!(spare >> scene & 1u)) ++scene;
            remember(note);
            setPad(note, demoPad(scene));
            sayFrames_ = 0;
        }
        want_ = -1;
        if (!wasPlaying_ || selected_ < 0) select(note);   // a running sequence doesn't take the page away from you
        if (!getBool(kVideo)) return;
        const uint32_t s = stage_.info(note) & 255u;
        if (s == TUBE_PAD_READY || s == TUBE_PAD_NONE || s == TUBE_PAD_LOOKING) stage_.hit(note, !wasPlaying_);
        else if (s == TUBE_PAD_COPYING || s == TUBE_PAD_QUEUED) stage_.loading(note);   // the screen shows how far it is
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
        char b[16];
        std::snprintf(b, sizeof b, "%c%02d ", 'A' + padOf(note) / kCards, padOf(note) % kCards + 1);
        return b + noteName(note);
    }
    void bank(int b) { if (b != cardsAt_) { cardsAt_ = b; put(kCardsPage, 2 * kBanks + b); relist_ = true; } }
    void turnTo(int note) { bank(padOf(note) / kCards); }
    void sayEmpty() { say(copiedPath_[0] ? kPasteHere : kNothing); }
    void putHere(int note)   // an empty pad was tapped on the page: it gets the chosen video or scene, without playing it. With none chosen it's selected
    {
        if (pick_[0]) { noteOn(note); return; }
        if (want_ < 0 || !(spareScenes() >> want_ & 1u)) 
        {
            want_ = -1;
            if (note == selected_) { select(-1); return; }
            select(note);
            sayEmpty();
            return;
        }
        remember(note);
        setPad(note, demoPad(want_));
        want_ = -1; sayFrames_ = 0;
        select(note);
    }
    bool lamp(int card) const { const int n = cards_[card].load(std::memory_order_relaxed); return n >= 0 ? n == selected_ : n <= kSpare ? kSpare - n == want_ : selected_ >= 0 && noteAt(cardsAt_, card) == selected_; }
    // The play button on a pad: its video in the preview's place, whatever Video says. It never puts a video on a pad
    bool playLamp(int card) const { const int n = cards_[card].load(std::memory_order_relaxed); return n >= 0 && n == trying_; }
    void tryOut(int note)
    {
        if (note < 0) return;
        if (stops(note)) { select(note); say(kStopPad); return; }
        if (note == trying_) { stage_.tap(TUBE_TRY_STOP); expectTry(-1); return; }
        select(note);
        const uint32_t s = stage_.info(note) & 255u;
        if (s != TUBE_PAD_READY && s != TUBE_PAD_NONE && s != TUBE_PAD_LOOKING) { say(kNotYet); return; }
        if (wasPlaying_ && stage_.busy()) { say(kBusy); return; }   // while a sequence plays videos, the show goes on
        stage_.tap(TUBE_TRY, note);
        expectTry(note);
    }
    void expectTry(int note) { trying_ = note; tryFrames_ = rate_ * 6 / 10; showPlays(); }   // the button follows the finger, and then the stage
    void showPlays() { for (int i = 0; i < kCards; ++i) put(kPlay0 + i, playLamp(i)); put(kTry, trying_ >= 0); }
    void followTry(int frames)
    {
        const int now = stage_.trying();
        if (now == trying_) { tryFrames_ = 0; return; }
        if (tryFrames_ > 0 && (tryFrames_ -= frames) > 0) return;
        trying_ = now;
        showPlays();
    }
    void select(int note)   // or -1
    {
        if (note >= 0) turnTo(note);
        if (note == selected_) return;
        selected_ = note;
        for (int i = 0; i < kCards; ++i) put(kCard0 + i, lamp(i));
        showSelected();
    }
    void showSelected()
    {
        editing_ = false;
        selectedShown_.store(selected_, std::memory_order_relaxed);
        mine_ = selected_ < 0 ? 0u : tube_id(pads_[selected_].path);
        for (int i = 0; i < TUBE_ROWS; ++i) put(kRow0 + i, rowLit(i));
        showAllStop();
        if (at_ == TUBE_AT_VIDEOS && mine_ && shown_ != mine_) { shown_ = mine_; stage_.tap(TUBE_SHOW, selected_); }
        for (int i = kPadPlace; i <= kPadInfo; ++i) nudge(i);
        showEdits();
        nudge(kTitle); redraw(kStart); redraw(kStop); redraw(kLoopLen);
    }
    void showAllStop() { allStopShown_ = selected_ >= 0 && stops(selected_); put(kAllStop, allStopShown_); }
    void showCards()
    {
        if (relist_)
        {
            relist_ = false;
            showSelected();
            used_ = 0;
            for (int n = 0; n < TUBE_NOTES; ++n) used_ += filled(n);
            int list[kCards], scene = 0;
            const unsigned spare = spareScenes();   // these wait on the first empty pads
            for (int i = 0; i < kCards; ++i)
            {
                const int n = noteAt(cardsAt_, i);
                while (scene < kScenes && !(spare >> scene & 1u)) ++scene;
                list[i] = filled(n) ? n : scene < kScenes ? kSpare - scene++ : -1;
            }
            put(kCardsPage, 2 * kBanks + cardsAt_);
            for (int i = 0; i < kCards; ++i)
            {
                cards_[i].store(list[i], std::memory_order_relaxed);
                nudge(kCardNote0 + i); nudge(kCardName0 + i); nudge(kCardMore0 + i);
                put(kCard0 + i, lamp(i));
                put(kPlay0 + i, playLamp(i));
            }
        }
        for (int i = 0; i < kCards; ++i) { const int n = cards_[i].load(std::memory_order_relaxed); put(kFilled0 + i, n >= 0 && !stops(n)); }
        put(kSpot, selected_ < 0 ? 0 : padOf(selected_) % kCards + 1);   // lamps: whatever else changes them, they say what we say
        showPointer();
        int copying = -1;
        for (int i = 0; i < kCards; ++i)
        {
            const int n = cards_[i].load(std::memory_order_relaxed);
            const uint32_t v = n <= kSpare ? stage_.demo() : n < 0 ? 0u : stage_.info(n);
            if (v != infoSeen_[i]) { infoSeen_[i] = v; nudge(kCardMore0 + i); }
            if ((v & 255u) == TUBE_PAD_COPYING && n >= 0) copying = (int)(v >> 8);
        }
        const uint32_t mine = selected_ < 0 ? 0u : stage_.info(selected_), length = selected_ < 0 ? 0u : stage_.lengthMs(selected_);
        if (mine != mineSeen_ || length != mineLength_) { mineSeen_ = mine; mineLength_ = length; nudge(kPadInfo); }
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
    // Two lines of 12 characters fit on a pad. A long name keeps its end: that's where the numbers are.
    static std::string wrap(const std::string& s, bool second, size_t kLine = 12)
    {
        std::vector<size_t> at;   // where each character starts: they can be several bytes
        for (size_t i = 0; i < s.size(); ++i) if ((s[i] & 0xC0) != 0x80) at.push_back(i);
        const size_t n = at.size();
        at.push_back(s.size());
        if (n <= kLine) return second ? std::string(" ") : s;
        size_t cut = kLine, next = kLine;
        bool space = false;   // at a space if there is one, otherwise after a dash
        for (size_t i = kLine; i >= 4 && !space; --i) if (s[at[i]] == ' ') { cut = i; next = i + 1; space = true; }
        for (size_t i = kLine - 1; i >= 4 && !space; --i) if (s[at[i]] == '_' || s[at[i]] == '-') { cut = next = i + 1; space = true; }
        if (!second) return s.substr(0, at[cut]);
        if (n - next <= kLine) return s.substr(at[next]);
        return "..." + s.substr(at[n - (kLine - 2)]);
    }
    bool empty(int note) const { tube_pad p = {}; copyOut(&p, &pads_[note], sizeof p, false); return !p.path[0] && p.how.job == TUBE_JOB_VIDEO; }   // for the UI thread
    double trimMs(int note) const   // for the UI thread: how much of the clip Start and Stop leave, which is what Loop length is of
    {
        if (note < 0) return 0;
        tube_pad p = {};
        copyOut(&p, &pads_[note], sizeof p, false);
        const double length = stage_.lengthMs(note), end = p.how.out_ms ? (double)p.how.out_ms : length;
        return std::max(0.0, end - p.how.in_ms);
    }
    std::string padName(int note) const
    {
        tube_pad p = {};
        copyOut(&p, &pads_[note], sizeof p, false);
        if (p.how.job == TUBE_JOB_STOP) return "All stop";
        if (isDemo(p)) return kSceneNames[sceneOf(p)];
        std::string s = p.path;
        s = s.substr(s.find_last_of('/') + 1);
        s = s.substr(0, s.find_last_of('.'));
        return s.empty() ? std::string(" ") : s;
    }

    // ----- the status line. A code goes to formatValue, and nudging the parameter makes the MPC read the words again
    enum { kArmed = 100, kOff, kPutOn, kNothing, kNotYet, kCleared, kPickOne, kNoPads, kScenesSoon, kSure, kSceneFor, kCopying, kCopied, kPasted, kCopyFirst, kPickFirst, kSureReset, kHitA1, kA1Set, kStopFirst, kPasteHere, kPastedAll, kPutInstead, kNoUndo, kUndone, kUndoneAll, kClearedAll, kHasIt, kBusy, kFolderFirst, kGetting, kGot,
           kAllStopSet, kAllStopped, kStopPad, kClearFirst, kCornerSet, kRolled };
    void say(int what) { said_ = what; sayFrames_ = rate_ * 5 / 2; ++saidCount_; }
    void showStatus(int frames)
    {
        if (sayFrames_ > 0) sayFrames_ -= frames;
        int s = (int)stage_.status();
        if (s == StageLink::Ready)
        {
            if (sayFrames_ > 0) s = said_;
            else if (pick_[0]) s = kArmed;
            else if (getting_.state == TUBE_FETCH_LOOKING || getting_.state == TUBE_FETCH_GETTING) s = kGetting;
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
            case kFolderFirst:             return "Pick a folder first";
            case kGetting:
            case kGot:
            {
                tube_fetch f = {};
                if (s == kGot) copyOut(&f, &got_, sizeof f, false);   // the next one may be on its way already
                else if (!stage_.fetch(f)) return " ";
                if (f.state == TUBE_FETCH_FAILED) return f.say;
                if (f.state == TUBE_FETCH_DONE) return std::strncmp(f.say, "yt-dlp ", 7) == 0 ? f.say : "Saved " + shorten(f.say, 24);
                if (f.state == TUBE_FETCH_GETTING) return "Downloading " + std::to_string(f.percent) + "%" + (f.waiting ? ". " + std::to_string(f.waiting) + " more" : "");
                return std::strncmp(f.say, "Updating", 8) == 0 ? f.say : "Looking up the video";
            }
            case kArmed:                   return "Now hit a pad to put it on";
            case kPutOn:                   return "On " + place(saidNote_.load(std::memory_order_relaxed)).substr(0, 3) + ". More? Hit empty pads";
            case kPutInstead:              return "On " + place(saidNote_.load(std::memory_order_relaxed)).substr(0, 3) + " now. Undo is on PADS";
            case kHasIt:                   return "It's on " + place(saidNote_.load(std::memory_order_relaxed)).substr(0, 3) + " already";
            case kNoUndo:                  return "Nothing to undo";
            case kUndone:                  return place(saidNote_.load(std::memory_order_relaxed)).substr(0, 3) + " is back as it was";
            case kUndoneAll:               return "Your pads are back";
            case kClearedAll:              return "All clear. Undo brings it back";
            case kAllStopSet:              return place(saidNote_.load(std::memory_order_relaxed)).substr(0, 3) + " stops every video";
            case kAllStopped:              return "Stopped every video";
            case kStopPad:                 return "That pad stops every video";
            case kClearFirst:              return "Clear that pad first";
            case kCornerSet:               return std::string("Preview plays ") + kCorners[std::min(3, std::max(0, getInt(kCorner)))];
            case kRolled:                  return "Random settings. Undo on PADS";
            case kNothing:                 return "Nothing on that pad yet";
            case kNotYet:                  return "Not ready yet. See PADS";
            case kBusy:                    return "Stop the sequence to preview";
            case kCleared:                 return "Pad cleared";
            case kPickOne:                 return "Tap a pad here first";
            case kCopying:                 return "Loading " + std::to_string(std::max(0, copying_.load(std::memory_order_relaxed))) + "%. Then it can play";
            case kCopied:                  return "Copied. Hit a pad, then Paste";
            case kPasted:                  return "Settings pasted";
            case kPastedAll:               return "Pasted on " + place(saidNote_.load(std::memory_order_relaxed)).substr(0, 3);
            case kPasteHere:               return "Empty. Tap Paste to fill it";
            case kCopyFirst:               return "Copy a pad first";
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
    tube_pad pads_[TUBE_NOTES];
    char folder_[TUBE_PATH] = {};
    // a loaded project on its way to the audio thread
    std::unique_ptr<Project> staged_;
    std::atomic<uint32_t> stagedSeq_{0}, takenSeq_{0};
    std::atomic<bool> taking_{false}, fresh_{true};
    // audio thread
    bool settled_ = false;   // we have pads of our own: version 0.1's notes no longer count
    bool told_ = false, publish_ = false, relist_ = true, wasPlaying_ = false, statusSent_ = false;
    std::atomic<int> a01_{kFirst};   // the note pad A1 plays
    tube_pad moved_[TUBE_NOTES];     // room for Set A1 to move the pads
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
    // the wheel
    int afterSeen_ = 0, cornerSeen_ = -1;
    bool allStopShown_ = false;   // what the All stop button is lit as: see readButtons
    uint32_t seed_ = 0x9e3779b9u;   // the dice
    tube_fetch getting_ = {}, got_ = {};   // how it's going, and how the last one ended
    uint32_t fetchSeen_ = 0;
    int at_ = TUBE_AT_VIDEOS, pointAt_ = -1, turnIdle_ = 0;
    bool pointing_ = false;
    float turnSeen_ = .5f, turned_ = 0;
    float padSeen_ = .5f, padTurned_ = 0;   // the same for the wheel on the selected pad
    int padIdle_ = 0;
    int trying_ = -1, tryFrames_ = 0;   // the pad whose play button is lit, and how long to wait for the stage to agree
    int want_ = -1;   // the built-in scene tapped on the PADS page: the next pad gets it
    int modeShown_ = -1, first_ = 0, total_ = 0, slider_ = kScrollTop;   // first_: the video we asked to see on the top row
    uint32_t opened_ = ~0u;
    uint32_t viewSeq_ = 0, infoCount_ = 0, infoSeen_[kCards], mineSeen_ = 0, mineLength_ = 0;
    char pick_[TUBE_PATH] = {}, armed_[TUBE_PATH] = {} /* the same, as we last saw it */, incoming_[TUBE_PATH] = {};
    bool placed_ = false;   // it's on a pad already
    uint32_t mine_ = 0, shown_ = 0, jumped_ = 0;   // the selected pad's video, and the one the list was last scrolled to: tube_id()
    // Undo
    Before before_[kUndos] = {};
    uint32_t befores_ = 0, step_ = 0;
    int undos_ = 0;
    tube_row rows_[TUBE_ROWS] = {};
    // written by the audio thread, read for the words
    std::atomic<int> cards_[kCards];
    std::atomic<int> selectedShown_{-1}, copying_{-1},  saidNote_{0}, statusShown_{0}, infoShown_{0};
};

} // namespace

MPC_PLUGIN_ENTRY(MPCTube)

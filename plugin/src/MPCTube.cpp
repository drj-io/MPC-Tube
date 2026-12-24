// MPC Tube: hit a pad, get a picture.
//
// An instrument that makes no sound. It turns notes into scenes and hands them to the stage, a separate program that
// plays the video (StageLink.h, ../player/src/stage.c).
//
// Pads: a new instrument gives its scenes to the first four different notes it gets, in order. Tap a scene and hit a pad
// to change it. The notes are ordinary parameters, so the project saves them.
#include "StageLink.h"
#include "FinalizeOnUnload.h"

namespace {

enum
{
    kUnused,                   // the MPC flicks parameter 0 up and down on every load, so nothing lives here
    kVideo, kAfter,
    kNote0,                    // -1 = no pad yet
    kAssign0 = kNote0 + TUBE_SCENES,
    kForget = kAssign0 + TUBE_SCENES,
    kStatus, kInfo,
    kCount
};
const char* const kScenes[TUBE_SCENES] = { "Night Drive", "Mirror Ball", "Levels", "Tunnel" };

class MPCTube : public mpc::Plugin
{
public:
    MPCTube() : Plugin(makeInfo())
    {
        hidden(mpc::boolParam("unused", "Unused", false));
        addParam(mpc::boolParam("video", "Video", true));
        addParam(mpc::choiceParam("after", "Scene Ends", { "MPC screen", "Loop", "Hold" }, TUBE_AFTER_MPC));
        const std::string n[TUBE_SCENES] = { "1", "2", "3", "4" };
        for (int i = 0; i < TUBE_SCENES; ++i) hidden(mpc::intParam(("note" + n[i]).c_str(), ("Pad " + n[i]).c_str(), -1, 127, -1));
        for (int i = 0; i < TUBE_SCENES; ++i) hidden(mpc::boolParam(("assign" + n[i]).c_str(), ("Set Pad " + n[i]).c_str(), false));
        hidden(mpc::boolParam("forget", "Forget Pads", false));
        hidden(mpc::intParam("status", "Status", 0, 99, 0));
        hidden(mpc::intParam("info", "Last Cut", 0, 99, 0));
    }

    void prepare(double sampleRate, int) override
    {
        infoFrames_ = (int)(sampleRate / 5);
        stage_.start();
    }
    void reset() override { disarm_.store(true, std::memory_order_release); }   // any thread: process() does the work

    void process(mpc::ProcessContext& ctx) override   // the framework has already filled the outputs with silence
    {
        stage_.playing();
        stage_.settings(getBool(kVideo), getInt(kAfter));

        // STOP always gives the MPC's screen back.
        if (wasPlaying_ && !ctx.transport.playing) stage_.clear();
        wasPlaying_ = ctx.transport.playing;

        readButtons();
        for (int i = 0; i < ctx.numMidiEvents; ++i)
            if (ctx.midi[i].isNoteOn()) noteOn(ctx.midi[i].note());
        showStatus(ctx.numFrames);
    }

    bool formatValue(int index, float plain, std::string& out) override
    {
        if (index >= kNote0 && index < kNote0 + TUBE_SCENES)
        {
            const int note = (int)std::lround(plain);
            if (note < 0) { out = "No pad yet"; return true; }
            static const char* const names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            char b[24];
            std::snprintf(b, sizeof b, "Note %d, %s%d", note, names[note % 12], note / 12 - 2);   // 60 is C3 on the MPC
            out = b;
            return true;
        }
        if (index == kStatus) { out = statusText(statusShown_.load(std::memory_order_relaxed)); return true; }
        if (index == kInfo)
        {
            const int ms = infoShown_.load(std::memory_order_relaxed);
            out = ms > 0 ? "Last cut took " + std::to_string(ms) + " ms" : std::string(" ");
            return true;
        }
        return false;
    }

private:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "MPC Tube";
        i.vendor = "Slow Ops";
        i.uniqueId = MPC_FOURCC('S', 'M', 't', 'b');
        i.version = 100;
        i.isInstrument = true;
        i.numInputs = 0;
        i.numOutputs = 2;
        return i;
    }
    void hidden(mpc::Param p) { p.automatable = false; addParam(p); }
    void put(int i, int plain)   // change a parameter of our own and tell the screen
    {
        if (getInt(i) == plain) return;
        set(i, (float)plain);
        notifyHostParameterChanged(i);
    }

    void readButtons()
    {
        if (disarm_.exchange(false, std::memory_order_acq_rel))   // a loaded project never starts in "hit a pad" mode
        {
            armed_ = -1;
            for (int i = 0; i < TUBE_SCENES; ++i) put(kAssign0 + i, 0);
            put(kForget, 0);
        }
        if (armed_ >= 0 && !getBool(kAssign0 + armed_)) armed_ = -1;   // tapped again: never mind
        for (int i = 0; i < TUBE_SCENES; ++i)
            if (i != armed_ && getBool(kAssign0 + i))
            {
                if (armed_ >= 0) put(kAssign0 + armed_, 0);
                armed_ = i;
            }
        if (getBool(kForget))
        {
            put(kForget, 0);
            if (armed_ >= 0) put(kAssign0 + armed_, 0);
            armed_ = -1;
            for (int i = 0; i < TUBE_SCENES; ++i) put(kNote0 + i, -1);
        }
    }

    void noteOn(int note)
    {
        int scene = -1, free = -1;
        for (int i = TUBE_SCENES - 1; i >= 0; --i)
        {
            const int n = getInt(kNote0 + i);
            if (n == note) scene = i;
            if (n < 0) free = i;
        }
        if (armed_ >= 0)   // setting a pad. Don't play: the video would cover the page
        {
            if (scene >= 0 && scene != armed_) put(kNote0 + scene, -1);   // one pad, one scene
            put(kNote0 + armed_, note);
            put(kAssign0 + armed_, 0);
            armed_ = -1;
            return;
        }
        if (scene < 0)
        {
            if (free < 0) return;
            scene = free;
            put(kNote0 + scene, note);
        }
        if (getBool(kVideo)) stage_.hit(scene, !wasPlaying_);
    }

    // The status line. A code goes to formatValue, and nudging the parameter makes the MPC read the text again.
    enum { kArmed = 100, kOff = 200 };
    void showStatus(int frames)
    {
        const int s = armed_ >= 0 ? kArmed + armed_ : (stage_.status() == StageLink::Ready && !getBool(kVideo)) ? (int)kOff : (int)stage_.status();
        if (s != statusShown_.load(std::memory_order_relaxed) || !statusSent_)
        {
            statusShown_.store(s, std::memory_order_relaxed);
            statusSent_ = true;
            nudge(kStatus);
        }
        if ((sinceInfo_ += frames) < infoFrames_) return;   // five times a second at most
        sinceInfo_ = 0;
        const uint32_t n = stage_.shown();
        if (n == infoCount_) return;
        infoCount_ = n;
        infoShown_.store(stage_.lastMs(), std::memory_order_relaxed);
        nudge(kInfo);
    }
    void nudge(int i) { set(i, (float)((getInt(i) + 1) % 100)); notifyHostParameterChanged(i); }

    static std::string statusText(int s)   // 31 characters at most
    {
        if (s >= kArmed && s < kArmed + TUBE_SCENES) return std::string("Hit the pad for ") + kScenes[s - kArmed];
        switch (s)
        {
            case kOff:                     return "Video is off";
            case StageLink::Waiting:       return "Getting ready";
            case StageLink::Loading:       return "Loading the videos";
            case StageLink::Ready:         return "Ready. Hit a pad";
            case StageLink::Elsewhere:     return "Already on another track";
            case StageLink::Needs64:       return "Needs a 64-bit MPC";
            case StageLink::NoFile:        return "Can't start the video player";
            case StageLink::NoScreen:      return "Can't reach the screen";
            case StageLink::ScreenTrouble: return "Screen too slow. Video stopped";
            case StageLink::ClipTrouble:   return "Can't read the video file";
            case StageLink::NoMemory:      return "Not enough free memory";
            case StageLink::Crashing:      return "The video player keeps stopping";
            default:                       return " ";
        }
    }

    StageLink stage_;
    std::atomic<bool> disarm_{true};
    std::atomic<int> statusShown_{0}, infoShown_{0};
    bool wasPlaying_ = false, statusSent_ = false;
    int armed_ = -1;
    int infoFrames_ = 8820, sinceInfo_ = 0;
    uint32_t infoCount_ = 0;
};

} // namespace

MPC_PLUGIN_ENTRY(MPCTube)

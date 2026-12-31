# Architecture

How MPC Tube works inside the MPC. The first [plugin](../plugin/README.md) follows this design, and has run on the XL since 2026-12-23.

Each claim about the hardware is marked:

- **Seen**: checked on our own MPC XL and Live III on 2026-12-22, read-only.
- **Noted**: recorded in our earlier MPC projects, on the device named.
- **Bet**: we think so, and nobody has tested it here.

## The short version

A normal plugin page can't show video. The MPC draws those pages itself, and one small animated strip at 15 fps used 25 to 55% of a processor core (**Noted**). So the job is split in two:

```mermaid
flowchart LR
  A[Pads] --> P
  B[External MIDI] --> P
  C[Clips and other tracks] --> P
  P["<b>Plugin</b><br/>receives notes,<br/>saves your pads"] -- "tiny messages,<br/>shared memory" --> V["<b>Stage</b><br/>separate program,<br/>plays the video"]
  V -- "its own display layer" --> S[MPC screen]
  V -- "a ring of samples,<br/>shared memory" --> P
  P -- "its two outputs" --> M[MPC mixer]
```

| Part | Job | Hard rule |
|---|---|---|
| **Plugin** | An instrument. Receives notes, holds the scene map, starts and stops the stage, and copies the sound the stage has mixed into its outputs | Never opens files, waits or allocates memory on the audio thread |
| **Stage** | Finds the videos, prepares them, puts them on a display layer above the MPC's own, and mixes their sound into a ring for the plugin | Runs on its own, so if it crashes the MPC keeps playing. Leaves when the plugin or the MPC app goes away |

An earlier design had a third part, a display add-in loaded into the MPC app. We dropped it: borrowing the app's display connection works from outside, needs no restart, and leaves nothing to reload after a reboot.

## What the hardware has

| | Status |
|---|---|
| Both devices run 64-bit Linux 6.18 with a real-time kernel | Seen |
| A hardware video decoder is available (`rockchip,rk3568-vpu-dec`) | Seen |
| A second hardware decoder for AV1 is available | Seen |
| An image scaler and rotator is available (`rockchip-rga`) | Seen |
| The graphics chip has a driver (`panthor`) and a render device | Seen |
| The bigger RK3588 decoder is **not** enabled in Akai's kernel | Seen |
| No FFmpeg or GStreamer libraries turned up in `/usr/lib`, so we'd ship our own decoder software | Seen |
| About 198 GB free on the XL's internal drive and 79 GB on the Live III's | Seen |
| Ordinary software decoding is enough for one clip: 190 fps on the XL's three free small cores, with flat artwork | Seen, XL only |
| The MPC app pins MIDI to core 3 and audio to cores 4 to 7, which leaves cores 0 to 2 for video | Seen, XL only |
| The spare layer takes the format video decoders produce (NV12), so there's no color conversion to do | Seen, XL only |
| The hardware decoder handles H.264 up to 1080p, plenty for a 1280 × 800 screen | Bet |
| The hardware decoder needs extra work from us: FFmpeg 9.0.1 has no support for this kind (V4L2 "stateless") | Seen in its source |
| The screen chip has 8 layers. The MPC uses only the bottom one, so **7 sit idle above it** | Seen |
| Both screens are driven as 800 × 1280 portrait. From the reported clock they refresh at about 56 Hz (XL) and 57 Hz (Live III), not exactly 60 | Seen |
| Memory available while the MPC app was running: 13.1 GB of 16 on the XL, 2.5 GB of 8 on the Live III | Seen |
| Graphics libraries (EGL, OpenGL ES, GBM, Mesa 24.3.4) are installed | Seen |
| Those libraries can really drive the graphics chip from our own process | Bet |
| Picture buffers don't need the small reserved memory pool. Ours took 4 MB each on the XL, where the pool had 1.4 MB free when we checked | Seen, XL only |

## Getting frames on the screen

This is the make-or-break part. There are two routes.

**Route A: a separate display layer (preferred).** Screen chips can stack several images in hardware. The add-in would put video on its own layer, above the MPC's. The MPC's drawing is never touched, and hiding the layer brings its screen straight back. **Seen:** on both devices, seven layers above the MPC's are idle. **Seen, XL only:** we can switch one on. [hello-glass](../spikes/hello-glass/README.md) showed a still picture for five seconds over the running MPC app and removed it cleanly. [moving-glass](../spikes/moving-glass/README.md) then ran at 30 fps for 30 seconds with no dropped frames, while the MPC sat idle. With someone switching screens and playing music, it dropped 4.7% of frames, and the music still sounded good to the person playing. The [player](../player/README.md) has a better update loop, and dropped 5 of 1,350 frames of a real MP4 while someone switched screens (**Seen, XL only**). Only the program in charge of the display may do that, and that's the MPC app.

There are two ways to act on its behalf:

- **Borrow its display connection** from a separate root process (`pidfd_getfd`). This needs no restart, so it's how we test. **Seen:** it works on the XL. The borrowed connection is shared, so the tool must not change its settings, and must remove its layer when it exits. Our picture's buffer belongs to our own process, so the system should also remove it if that process dies (**Seen, Live III**, 2026-12-23: we killed it mid-picture and the MPC's screen came straight back).
- **Work from inside the MPC app** as an add-in. This is the fallback if borrowing causes trouble. Loading an add-in restarts the app.

The borrowed connection also counts as the MPC app's own. If we kept it open after the app quit, a restarted app might not get the display, so the stage leaves as soon as the app is gone (tested on a Mac only).

**Route B: paint over the MPC's picture.** The add-in catches each screen update and paints our frame on top. **Noted:** this works on the MPC Sample. That device has a small 320 × 240 screen on a different kind of connection, so it's encouraging but proves little about the XL.

Lessons already paid for:

- An add-in or tool that opens the display before the MPC does can stop the MPC from starting. It must give up display control straight after opening it (**Noted**).
- On the MPC Sample, refreshing the full screen 16 times a second made pad hits up to 80 ms late. Sending only what changed fixed it (**Noted**). So we measure pad timing at every step.
- The MPC draws its screen turned 90° clockwise on the XL (**Seen**). Clips can be turned the same way when they're converted. The Live III's panel is mounted the other way round, so it needs three quarter turns (**Seen**, 2026-12-23). Both are read from the device: see [keyed-glass](../spikes/keyed-glass/README.md).
- On a plugin track the pads play what Pad Perform says, starting at the project's base note and octave. Chromatic at octave 2 makes A1 note 48, C2 (**Seen, Live III**, 2026-12-23). In 8 of the user's projects the octave was 2 (5 times), 0, 3 and 5. A drum program starts at 36 instead (**Seen**, 7 saved programs), also when it's routed to the plugin's track. That's how the user plays, so the page starts at 36.
- A pad sends a plugin its note, velocity (2 to 127 seen) and pressure, but not where on the pad you hit it. That's the same from a drum track that sends to the plugin and on the plugin's own track, with MPE off (**Seen, Live III**, 2026-12-23). Turning MPE on in the plugin changes nothing: the pads still send channel-1 note-on with poly aftertouch, with no per-note channel, no pitch bend and no CC 74 (**Seen, Live III**, firmware 3.11.0, 2026-12-26). The firmware knows about MPE and about the MPCe pads' X/Y (its strings include "MPE output", "Send MPCe pad events as MPE", "X to Pitch", "Y to Slide" and "Track Type does not support MPE", and each MIDI input port in `/data/Settings/MPC/MPC.settings` carries an `"mpe"` flag), but none of it is offered for a plugin track: Track Settings, the channel strip's I/O tab and Preferences all show no MPE section, and the Pads port's flag is `false` with no way to change it (**Seen, Live III**, 2026-12-26). So X/Y does not reach a plugin through the MPC app here. **Bet** on the XL: untried, it wouldn't resolve. The MPC's quadrant strings ("NW Quad X-Axis", "XY Pad FX Rack Mode") belong to the on-screen XY pad, not to pad position, so Q-Links are not a way in either. Pad position is, however, fully implemented for the MPC's own programs: `Pad X Position` and `Pad Y Position` are modulation sources in a drum program's Mod Matrix (shown as "% Left/Right" and "% Up/Down"), and the firmware ships factory presets built on them, such as `086-MPCe-Y Layer Split.xid`, whose first mod link is live (**Seen, Live III**, 2026-12-26). That engine modulates the program's own parameters by crossfading layers, which is the layered model this project rejected, and a plugin cannot be a mod target: a plugin track has no Mod Matrix. The pads do put X on CC 0 and Y on CC 1, full range, immediately before each note-on, on the front panel's own ALSA port `MPC LIVE III:Private` (client 16, port 1) (**Seen, Live III**, 2026-12-26, read through the remote add-in). But nothing outside the MPC app can read it: the app holds that port's rawmidi substream open (`/proc/asound/card0/midi0` shows Input 1 owned by the MPC app's pid), so the matching sequencer port `16:1` has no connections and subscribing to it fails with `EAGAIN`, while `amidi -p hw:0,0,1 -d` fails with `EBUSY` (**Seen, Live III**, 2026-12-26). Pad position is therefore out of reach from a plugin and from the stage alike. Only the remote add-in sees it, from inside the MPC app, and that is not something we can ship.
- **Sound comes out, and it comes out early.** The plugin declares two outputs and the framework hands it buffers it has never written to. Writing a 0.25 peak click into `ctx.outputs` on a note-on moved the plugin track's meter in the MPC's own mixer from -INF dB to -12.09 dB, which is that peak to within the meter's rounding (**Seen, XL**, 2026-12-29). So a plugin's audio reaches the MPC's mixer, and with it level, inserts, routing and recording, with nothing new needed to reach the hardware. How soon it could reach it was measured over 62 hits with the sound probe (`/tmp/mpc-tube-probe`, which times the gap from the plugin seeing a note-on to the first block in which it could play that hit): **average 3.6 ms, middle 3.0, 95% within 3.2, worst 17.9** (**Seen, XL**, 2026-12-29, built-in scenes, notes sent through the remote add-in). The picture over the same run took middle 10.5 ms, 95% within 18.4. Sound can therefore start about 7 ms before its picture, which is well inside the range people do not notice, and close enough to the note-on to sit with the MPC's own drums. **Bet** on the Live III: untried, but its picture timings are close to the XL's. The number does not include decoding — it assumes the first samples are already unpacked, the way `first_pictures()` keeps the first pictures. A clip's own sound then went the whole way: a 330 Hz tone in an MP4 on pad A01, carried in its ready copy, mixed by the stage into the shared ring and copied out in `process()`, moved the same meter from -INF dB to **-8.71 dB** with no probe running (**Seen, XL**, 2026-12-29). The two levels work there too: with the pad's own Sound off, or with All pads off, the same hit reads -INF, and with both back near the top it reads -9.41 dB, which is the two levels multiplied (**Seen, XL**, 2026-12-29). A sixth function key also showed up for the new SOUND page without anything else moving (**Seen, XL**, 2026-12-29).
- Pressing STOP with nothing running doesn't send a plugin all-notes-off (**Seen, Live III**, 2026-12-23). It restarts the plugin instead (`effMainsChanged`), which is how we know (**Seen, Live III**, 2026-12-23).
- A new build loads without restarting the MPC app: install it, then load the project again. Loading a project lets go of the old plugin first (**Seen, Live III**, 2026-12-23). Changed page pictures and a new tab showed up that way too (**Seen, Live III**, 2026-12-23).
- A page can show a button or a picture only while a parameter has certain values. Single buttons and text follow one that way on the VIDEOS page (**Seen, Live III**, 2026-12-23). The buttons of a group can do it too, as version 0.5.2 did (**Seen, Live III**, 2026-12-24).
- The data wheel turns whatever has the focus, and its push runs that component's `Enter Pressed` action (Akai's SDK docs: `../mpc-chess/docs/ui-reference.md`). A touch gives focus. Until then the wheel stays on the MPC's TRACK field, and a page that had the focus gets it back when you return to its tab. So the whole VIDEOS page is one component: the wheel turns its parameter List Turn, and the push flips List Press (**Seen, Live III**, 2026-12-24). On a Force, one click adds 0.01 to the value the MPC last read (**Noted** in `../mpc-vst-plugins/docs/NOTES.md`).
- The MPC draws no `Image` of fewer than 4096 pixels, and says nothing about it. Pictures of 64 x 64, 128 x 32 and 60 x 70 showed. 63 x 63, 40 x 100, 64 x 32, 56 x 56, 48 x 48 and 32 x 32 didn't, whatever the file was called and however big its place on the page (**Seen, Live III**, 2026-12-24). The pictures of buttons (56 x 72) and of the dot you drag (44 x 44) aren't held to that (**Seen, Live III**, 2026-12-24). So the 32 x 32 icons of the video list are saved 136 wide, the rest clear. The SDK's preview on a Mac draws small pictures anyway, so only the device shows this.
- A screenshot taken through the MPC app (`mpcctl shot`) shows the app's own drawing, never our video layer. `player/look.sh` saves what the display really shows: it reads every lit layer from the display and stacks them (**Seen, Live III**, 2026-12-24, with solid, see-through and shrunk video layers. **Bet** on the XL: untried there).
- `mpcctl press PAD1 --yes` plays pad A01 of the current track, and reaches the plugin like a finger does (**Seen, Live III**, 2026-12-24). That and `look.sh` together test a hit from this computer.
- Loading a project while the open one has unsaved changes brings up CANCEL, DON'T SAVE and SAVE PROJECT, and SAVE PROJECT goes on to a Save window and an overwrite question (**Seen, Live III**, 2026-12-24). Until it's answered, the old plugin keeps running.
- Another program can't listen to the front panel's buttons while the MPC app has them open (**Noted**).
- Our screen updates and the MPC's go through the same screen output. When both are busy, ours sometimes take two refreshes instead of one. The MPC app kept redrawing normally through a 45-second test (**Seen, XL only**). Longer runs are untested.

## Making it hit on time

Opening a file and finding a frame is too slow for a drum hit, so:

1. **Make a ready copy first.** The stage rewrites each video as full pictures only (JPEG), already sized and turned for that MPC's screen. Any picture then takes about 6 ms to unpack on one small core (**Seen, Live III**, 2026-12-23).
2. **Keep the start of every pad's video in memory.** The hit shows a ready picture while the next ones are unpacked.
3. **Stamp every note with its exact time,** so the player can keep video locked to the beat.

Memory for step 2: one picture is about 1.6 MB. Six for each of 16 pads is about 150 MB. The stage stops at 1.2 GB, or when the MPC has less than 700 MB left. Pads beyond that still play, but start a little later.

**Target:** the first frame appears within two screen refreshes of the note, about 36 ms at the refresh rates above. The first prototype averaged 30.5 ms from receiving the note, with 67% of hits inside the goal and 53 ms at worst (**Seen, XL only**). That leaves out the time from finger to note. The plugin's fast cut averages 9.8 ms, with 18.4 ms at worst over 489 hits (**Seen, XL only**, 2026-12-23).

**Drawing.** Times for one small core of the Live III, in a speed test with a made-up picture the size of a 690 × 1166 portrait clip, enlarged to fill the screen (**Seen, Live III**, 2026-12-23). In use, up to three cores share this work, along with the unpacking:

| Picture | 0.4.1 | 0.4.2 |
|---|---|---|
| One video, enlarged | 12.5 ms | 4.2 ms |
| A keyed video over it | 32.2 ms | 11.5 ms |
| Two keyed videos over the MPC's screen | 45.1 ms | 16.5 ms |

Playing real clips of that size, keyed and layered (**Seen, Live III**, 2026-12-23). The two sessions weren't the same performance:

| | 0.4.1 | 0.4.2 |
|---|---|---|
| Hits | 171 | 81 |
| Frames dropped, and shown | 67, 1,199 | 1, 1,056 |
| Fast cuts, average and worst | 25.7 and 64.4 ms | 14.1 and 33.4 ms |
| Fast cuts within 36 ms | 102 of 132 | 74 of 74 |
| Hits without the fast cut, average and worst | 41.7 and 90.5 ms | 23.1 and 44.9 ms |
| Drawing two videos, average and worst | 18.6 and 30.0 ms | 7.5 and 12.2 ms |

## Download from YouTube

A phone on the same network sends a YouTube link, and the MPC downloads the video into the folder in use. The MPCs have no Python, curl or FFmpeg (**Seen, XL and Live III**, 2026-12-24), so the plugin brings the released yt-dlp program for 64-bit ARM, which has Python inside, and QuickJS-ng, which yt-dlp needs for YouTube.

Plugins have every right on an MPC. This part listens to the network and handles data from the internet, so it's kept apart:

- **A program of its own.** `mpctube-get` serves the phone page and runs yt-dlp. If it fails, the pads play on. It shares the stage's cores, 0 to 2, at the lowest priority.
- **Only while it's needed.** The page is there while Download from YouTube is open, and the socket closes the moment it isn't: a download already on its way goes on without it. It answers private network addresses only, and only with the random code in its address. The connection isn't encrypted, so someone already listening in on the same Wi-Fi could send links too.
- **Nothing typed reaches a command.** Of the pasted text, only the 11 characters of the video's id are used.
- **No rights for yt-dlp.** It runs as the user `nobody` and passes the video through a pipe. Only `mpctube-get` writes files, under a hidden name until the video is complete.
- **Fixed versions.** `player/build.sh` checks both programs against fixed checksums. **Update yt-dlp** uses yt-dlp's own updater, which checks each release's published checksum. The plugin's own copy stays as it is.

It asks for H.264 up to 1080p, then for the sound on its own, in a second pass. YouTube has had no combined stream above 360 lines for some time (**Seen**, 2026-12-29: of 45 formats on a test video, exactly one, itag 18 at 640 x 360, carried both), and 360 lines is not enough for a 1280 x 800 screen. The sound is kept in a hidden file beside the video, and `ready_make` puts the two together when the copy is made, where there is time. A video whose sound won't come is still saved and plays silent. It writes 1 MB at a time and slows to about 1 MB a second while videos play, because the same drive may be playing a song's samples.

The Live III reaches YouTube with a verified connection (**Seen**, 2026-12-24). Internal drives (`/nvme`) can run programs, and USB drives and cards can't (**Seen, XL and Live III**, 2026-12-24). There, copies in memory are used. On the Live III, the stage starts `mpctube-get`, a Mac on the same network opens its page, and the code reads correctly from a picture of the real screen (**Seen, Live III**, 2026-12-24). A download has only run on a Mac.

## Sound

A video's own sound comes out of the plugin's track, so the MPC's mixer gives us level, inserts, sends, routing and recording for nothing. The audio thread's rule is unchanged: **everything expensive happens in the stage.**

- **In the ready copy.** The sound is decoded once and resampled to 48 kHz stereo signed 16-bit when the copy is made, and written after the picture index. Nothing decodes while a pad plays. The copy's magic went from `TUBEVID1` to `TUBEVID2` and `COPY_VERSION` went to 2, so every copy made before 0.8 is made again: one slow first hit per pad after upgrading.
- **A thread of its own.** `speaker.c` wakes every 2 ms, reads each sounding voice through its own `dup`ed handle, mixes the two voices with their levels, and keeps a lock-free ring in the shared block 120 ms ahead. Its own thread because painting can hold the main loop up for about 20 ms; its own handles so the main loop can drop a voice whenever it likes; and the mutex is never held across a read.
- **Depth is not latency, because a hit is spliced in.** 0.8.2 and before kept only 12 ms in the ring, on the reasoning that everything in it has to play before a new hit can be heard, so depth *is* latency. That made 12 ms the whole budget for a stall between two passes of the thread, and on a real session it was not enough: the Live III reported the ring short 8 times over 8525 hits, where the Mac's tests and a light XL run had never seen it short at all. Two things can take longer than 12 ms -- the thread waiting for the processor behind a paint, and `pick()`'s `pread` when a voice crosses the end of its in-memory chunk, which is a blocking read on the only thread that can refill. Since 0.8.3 the ring is kept 120 ms ahead and a hit does **not** queue behind it: `tube_splice()` gives the earliest ring frame the plugin has not played yet that the stage can safely reach, two of the plugin's blocks plus 3 ms past `taken`, and a new or changed voice is written *over* the ring from there. So the depth buys stall cover and costs no latency. The plugin publishes its block size in `tube_link.block` for that sum. Measured in the tests: the first sound of a hit arrives 4 blocks after it, about **11 ms**; with the splice taken out and the same 120 ms depth it is 42 blocks, about **121 ms**, which is the depth itself (**Seen, Mac**, 2026-12-30).
- **`filled` only ever goes forwards.** The rewrite happens underneath the plugin, not by moving the counter back: the plugin reads `filled - taken` as how much there is to play, and a step back would look like the stage having restarted and go silent. If the plugin takes a frame the stage has not rewritten yet, it plays a few more milliseconds of the old mix -- a splice a little early, never a gap.
- **The chunk window looks behind.** A recut re-renders from earlier in the clip than the last pass reached, so the 8192-frame window that `pick()` kept just ahead of the playing position would have missed and gone to the drive on every settings change. The window is now 32768 frames (128 KB a voice) with a quarter of it behind what was asked for, so going back over sound already written finds it in memory.
- **`process()` only copies.** It adds the ring's samples into its outputs, scales by All pads, and moves one counter. An empty ring is silence, not a stall, and a short block is only counted as sound lost once the ring has been keeping up. Over 21 hits on two sounding pads, with the MPC's screen being switched under them, the ring never ran short once, 2097 frames were shown with none dropped, and every hit reached the screen within 36 ms: fast cuts average 9.9 ms, first pictures average 9.8 (**Seen, XL**, 2026-12-29). That run was too light to find the starvation a real session did: see the splice bullet above.
- **Sound keeps the time.** A voice that is sounding takes its place in the clip from how much of the ring the MPC has played, never from `CLOCK_MONOTONIC`. The ring empties at exactly the rate the MPC plays it, so picture and sound cannot drift apart. A voice with no sound, and every voice while the MPC is not emptying the ring at all, keeps the clock.
- **The tuning really resamples.** A 4 s clip of a steady tone on a pad held the mixer's meter at full for about 3.5 s in tune, and for about 1.4 s at Semi +12, with no other change (**Seen, XL**, 2026-12-29). So the sound and the picture both run at the tuned rate on the hardware, not only in the tests.
- **Backwards and Bounce sound, since 0.8.4.** They were silent in 0.8.0 to 0.8.3 on the reasoning that AAC cannot be decoded backwards cheaply. That reasoning stopped applying the moment the copy carried its sound as plain interleaved 16-bit: nothing is decoded at play time either way, so a voice running the other way is only a step of its own sign through the same file. `at_of()` in `speaker.c` turns how far a voice has run into where it is, and that is the whole of it. Speed resamples, so the pitch moves with it, as on a sampler.
- **A reversed voice turns its read window round.** `pick()` keeps a quarter of its 32768-frame window the way the voice came from. Going backwards with the window still laid out ahead would have left only 8192 frames of useful sound and gone to the drive every 170 ms -- the blocking read the splice bullet above was written to stop. The window is laid out behind a voice that is running backwards, so a refetch is as rare either way, and a bounce turns it round twice a round.
- **The sound's round is the picture's round.** A bounce's pictures go there and back over `2 * (n - 1)` of them, because neither end is shown twice (`round_of` in `voice.c`), and the sound has to use the same round or the two drift apart every loop -- all the more so because a sounding picture takes its time from the sound. So a bounce's sound turns one picture short of the trim's end rather than at it. The alternative, running the sound over the full trim in that time, would have put the pitch out by about 29 cents on a one-second clip. A thirty-third of a second of a clip that a bounce never reaches is the better price. For the same reason the round is worked out from the picture count, not from how much sound the copy holds: a clip whose sound stops early now goes round with its pictures and is quiet at the end, where before it looped as soon as the sound ran out and slid away from them.
- **The phone code has a life of its own.** Nothing tells a plugin that you looked away from its page: the Akai SDK has no tab-visibility or focus callback, so the code for **Download from YouTube** cannot be taken off the MPC's screen when you switch tabs. Until 0.9.1 it stayed up for as long as the phone page was being served, which is the whole download. Since 0.9.1 the code comes off on two signals the downloader makes for itself: `get.c` says `S` the first time a request arrives carrying the right address, because that means a phone has the page and the code has done its job; and `fetch.c` gives up after 90 seconds if none comes (`code_wait`, which `MPCTUBE_CODE_WAIT` shortens for the tests). The page keeps being served through both, so the phone and the address on the plugin's page go on working; only the picture on the MPC's screen goes. Reopening the downloader makes a new code and waits afresh.
- **Loop length is a length, and what you see is a position.** Since 0.9.0, `tube_how.loop_ms` says how much of the trim one time round plays, counted back from the stop; the first time through always plays the whole trim, and every time after that starts at `out_ms - loop_ms`. Storing the length rather than the position is what lets the trim move afterwards without the loop sliding off it, and 0 keeps its old meaning of the whole trim, so projects from before it read right. Two places had to learn it: `place_of()` in `voice.c`, which now has a first round and a shorter one for everything after it, and `at_of()` in `speaker.c`, which does the same for the sound. Until 0.9.2 a backwards voice looped over the same pictures as a forward one, the piece nearest the stop, which it reached first and then ran away from: the pass ended at the trim's start and the repeat jumped back to the far end. The piece is now the last of the pictures *run*, so `place_of()` offsets it by `n0 - nl` whichever way they go and `frame_of()`'s turn puts it at the right end of the clip -- backwards it is the pictures nearest the start, and the repeat carries on from where the pass left off. `loop_begin` in `speaker.c` follows, sitting at `begin` for `WAY_BACK`, and the `TUBE_STILL_LOOP` marker shows `nl - 1` pictures in from the trim's start rather than `loop_in`, because that is where a repeat now begins. A bounce was wrong until 0.9.1: it bounced the whole trim first, so you heard the trim forwards, then all the way back, before the piece ever came round. Since 0.9.1 `turns_in()` marks a bounce over a shorter piece, and then the first time through runs forwards only and every time round after it starts at the piece's own end and runs back, which is where the turn left off: forwards to the stop, then there and back over the piece. `turn_in` in `speaker.c` does the same for the sound, so it turns round at the stop rather than running on past the end of the clip. The trim's last picture shows twice at the one moment the loop is entered, which is the turn; every round after that is seamless, and the sound is continuous throughout. A plain bounce, with the loop over the whole trim, is untouched. The page shows the position the loop starts at, which is where the marker picture comes from (`TUBE_STILL_LOOP`), because that is what you are listening for even though the slider is a length.
- **Speed and tuning are one setting in two units.** 25% to 400% is exactly -24 to +24 semitones, so Speed on PLAY and Semi and Fine on SOUND cover the same ground. What is stored and what plays is **cents**, in `tube_how.tune`; `how.speed` is kept in step as a rounded percent, because its sign still carries Backwards and because projects saved before 0.8.1 only have the percent. Cents are the ones kept because a percent cannot say ten cents: at 25%, one percent is more than half a semitone. Loading an older project turns its percent into cents. The two were seen moving together on the device: Semi at +12 read Speed 200%, and dragging Speed down to 25% read Semi -24 (**Seen, XL**, 2026-12-29).
- **Tuning mid-play does not restart the sound.** A speed change bumps the voice's serial, so the speaker would otherwise treat it as a new voice, jump to the clip's start, and -- because sound keeps the time -- drag the picture back with it. `describe()` in `speaker.c` therefore works out where the voice will be when the MPC reaches the ring frame being written (`(at - t0 + ahead_ms) * speed`) instead of starting from the trim point. That alone is not enough: `speaker_elapsed()` is what the main loop hangs the picture off, and it used to count from the ring frame the voice was handed over on, which is zero again after a change. The speaker therefore publishes the frame the voice *would* have begun on had it played from its trim all the way at the speed it has now, so the count carries across the change and neither sound nor picture goes back. Measured on a 1 s clip tuned right down 700 ms in: it ends 2.1 s after the hit, where starting over would be 4.2 s. On the device, a 30 s clip whose sound ramps up was stepped by one semitone 16 s in: the mixer meter went on climbing from where it was, 12.6% of the bar to 30%, instead of dropping back to the 9% it started at (**Seen, XL**, 2026-12-29).

## Hits that land together

- **Within one pass of the stage's loop, the newest hit wins.** The loop drains the whole shelf each time round, and a
  hit that arrives on top of one still waiting takes its place: by the time we can act, the finger has moved on, and
  showing the pad it has left would be showing a video nobody asked for. That is what makes a fast cut clean.
- **Except when they are the same tick.** A sequence firing two pads at once puts both note-ons in the shelf within
  microseconds, and the rule above played only one of them, whatever their layers or mute groups said -- the dropped one
  never reached `side_for()` at all. Since 0.8.2 a hit that lands on one already waiting is left in the ring
  (`tube_peek`) and starts on the next pass, one or two milliseconds later, underneath the hit that overtook it. Two
  videos at once is what the two sides are for. A second strike on the same pad still overtakes, so a retrigger is
  unchanged. Three at one tick give the last two.
- **Hits milliseconds apart were never at risk**: the loop runs every one to two milliseconds, so they land in different
  passes and both start. Only simultaneous ones collided, which is why this showed up in a sequence and not under
  fingers. The `layers` test strikes two ready pads in one block and compares the screen against the two composited:
  without the fix the first video is missing and the picture is 7 dB out.

## When things go wrong

| Problem | What should happen |
|---|---|
| Video can't keep up | Drop frames, show it in the plugin, leave audio alone |
| Stage crashes | Give the screen back, restart it, keep the music going |
| A download fails, or YouTube changed | Say why, leave no half file, and offer to update yt-dlp |
| Clip is missing | The pad says "File not found", and other pads still work |
| You need the MPC's screen mid-show | STOP hides the video, also when no sequence is playing. So does a pad set to **All stop**, which is the way to do it without reaching for the transport, and the way a sequence can do it |
| The MPC restarts | The plugin loads with the project and starts the stage itself (**Bet**) |

## Limits we accept

- Using the display this way is unofficial. An MPC update could break it, and Akai says that changes made with root access may void the warranty.
- Installing a plugin can mean restarting the MPC app, which loses unsaved work. Always ask first.

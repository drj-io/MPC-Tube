# Player

Programs that put video on the MPC's screen, over the running MPC app. Each is a single file with everything built in. Nothing is installed, and the MPC app isn't restarted.

- **mpctube-player** loops one MP4.
- **mpctube-pads** is the prototype for "hit a pad, get a picture". It cuts one MP4 into equal scenes and plays them from notes.
- **mpctube-stage** is the video half of the [plugin](../plugin/README.md), which starts it. It isn't meant to be started by hand.
- **mpctube-look** is a test tool. It saves what a person sees on the MPC's screen, video layer included, as a PNG. A screenshot from the MPC app can't: it only has the app's own drawing. `player/look.sh picture.png [host]` runs it on the MPC and brings the picture back. It only reads the display, and leaves one small file in the MPC's `/tmp`. Works on the Live III (2026-12-24). Untried on the XL.

## Use it

```sh
player/build.sh                                 # needs zig 0.17: set ZIG=/path/to/zig if it isn't on your PATH
player/convert.sh any-video.mp4 ready.mp4       # needs ffmpeg
```

Copy `player/.build/mpctube-player` and the converted clip to `/tmp` on the MPC. PID is the process named "MPC 3 Main".

```sh
./mpctube-player bench ready.mp4                # how fast it can decode, screen untouched
./mpctube-player dry  PID 15 ready.mp4          # rehearse for 15 seconds, screen untouched
./mpctube-player show PID 45 ready.mp4          # play for 45 seconds
```

Save the MPC project first. The player stops by itself on a display error, on an update slower than 250 ms, or if the MPC app goes away.

## Play it from pads

```sh
# Wait up to 300 seconds for the first hit, then run for 60. Cut the clip into 4 scenes
./mpctube-pads show PID 300 60 ready.mp4 4

# Rehearse with the screen untouched, and send 24 test hits, 330 ms apart, from a second shell
./mpctube-pads dry PID 20 10 ready.mp4 4
./mpctube-pads tap 24 330
```

While it runs, the MPC lists a MIDI device called **MPC Tube MIDI In**. Set a MIDI track's output to it and play. The first new note gets scene 1, the next new note scene 2, and so on. Each hit plays its scene once, and a new hit cuts to its own. Between scenes the MPC's own screen comes back.

Every frame is unpacked into memory first, at 1.5 MB each, so the 8-second test clip takes 369 MB. That's fine for a prototype on the XL, but it isn't the final design.

## How it works

- One thread decodes ahead into a pool of eight pictures, and another shows each one when it's due. A slow screen update uses up the pool instead of costing a frame.
- `src/speaker.c` is a thread of its own that keeps a short ring of sound in the shared block topped up, twelve milliseconds ahead. The plugin's `process()` only copies out of it. A thread of its own, because painting a picture can hold the main loop up for twenty milliseconds. A clip's sound is decoded and resampled to 48 kHz once, when its ready copy is made, so nothing decodes while it plays: the thread only reads and mixes.
- Where a voice has got to in its clip comes from the ring's own frame count, not the clock, so its pictures cannot drift away from its sound.
- It runs on processor cores 0 to 2. On the XL, the MPC app keeps MIDI on core 3 and audio on cores 4 to 7.
- `src/display.c` borrows the MPC app's display connection for one thing only: switching our layer. Our pictures belong to our own process.

## Results: pads

MPC XL, 2026-12-22, about a minute of someone playing pads through a MIDI track:

| | |
|---|---|
| Hits | 82 on 8 pads, and every one showed its picture |
| Note received to picture on screen | 30.5 ms on average, 53 ms at worst |
| Within the 36 ms goal | 55 of 82 (67%) |
| Frames | 791 shown, 2 dropped |
| Audio | The stream never restarted |

The clock starts when the note reaches our program and stops when the screen chip has switched to the picture. It leaves out the time from finger to note and the time the panel takes to draw, so the real delay is longer. Nobody has filmed it yet.

The slow hits are probably waiting behind other screen updates, ours and the MPC's: we saw 615 MPC redraws during the session. The plugin's stage program now tries this: when the video layer is already on, copy the first picture of a new scene straight into the buffer on screen, instead of waiting for a turn to switch.

## Results: looping one clip

MPC XL, 2026-12-22, with the 8-second [Neon Night](../clips/neon-night) clip and ordinary software decoding:

| | |
|---|---|
| Fastest decoding | 190 fps |
| Playing on screen at 30 fps for 45 s | 1,350 shown, 0 dropped |
| Processor use | About 40% of one small core |
| Audio | The stream never restarted, normal rate |
| MPC app | Kept running, logged nothing |

The MPC redrew its own screen zero times during that run, so we repeated it with someone switching screens on the MPC:

| 45 s at 30 fps, MPC busy | First test program | This player |
|---|---|---|
| Dropped | 64 of 1,350 (4.7%) | 5 of 1,350 (0.4%) |
| MPC redraws seen | 619 | 886 |
| Slowest update | 35 ms | 35 ms |

All five drops came in the first 15 seconds, and we don't know why. After that, 899 frames in a row were shown. Pictures reached the screen 15 to 20 ms after they were due on average, and 50 ms at worst. The audio stream never restarted, and the MPC's screen redrew normally afterwards.

**Not tested yet:** pad timing, heavy projects, real camera footage, which is harder to decode than flat artwork, long runs, and the Live III.

FFmpeg is built with video decoders (H.264, HEVC, ProRes, MPEG-4), audio decoders (AAC, MP3, ALAC, PCM), `swscale` and `swresample`, and nothing else. `player/licenses.txt` quotes the configure flags verbatim and has to be changed in the same commit as `build.sh`.

FFmpeg is under the LGPL 2.1 or later, and is built into these programs as a static library. The build has no GPL or non-free parts. `build.sh` keeps the license text beside the programs as `ffmpeg-license.txt`, and the plugin ships it in `Content/` next to `licenses.txt`, which names the version, the source and the exact configure flags, so FFmpeg can be changed and the stage relinked against it.

`build.sh` checks the FFmpeg download against a fixed checksum, but that checksum came from our own first download, not from a signature check.

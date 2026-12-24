# The MPC Tube plugin

An instrument for the MPC. Put it on a plugin track, hit a pad, and a video covers the screen. It makes no sound.

**Status, 2026-12-23:** version 0.1, with four built-in scenes, runs on an MPC XL. Version 0.2.0 adds your own videos and is installed on an MPC Live III. Version 0.2.1 adds the corner preview and the new page layout, and runs there too. Version 0.2.2 shows the built-in scenes before the first hit. It passes its tests on a Mac, and hasn't been on an MPC yet.

## Playing it

**Straight away:** the PADS page offers four built-in scenes: Night Drive, Mirror Ball, Levels and Tunnel. Hit any four pads and each takes the next one. To choose, tap a scene first, then hit its pad. The scenes step aside once you choose a folder. The first time ever, they take a few seconds to prepare.

**Your own videos:**

1. On the VIDEOS page, tap **Change folder**. Tap a drive, then folders, then **Use this folder**. **Up one folder** is at the top of the list. In a long list, drag the slider.
2. Tap a video, then hit every pad that should play it.
3. Tap the video again when you're done.

It plays MP4, MOV and M4V files with H.264, HEVC, ProRes or MPEG-4 video. Subfolders aren't searched.

- **The first time a video goes on a pad**, MPC Tube makes its own copy, and the PADS page shows the progress. On the Live III, a 30-second clip should take about half a minute in 1080p, or two and a half minutes in 4K HEVC. Copying pauses while a video plays.
- **PADS** lists the pads in use, lowest note at the bottom left. Hit or tap one to select it, then **Clear pad** empties it.
- **Get the MPC's screen back:** press STOP while the sequence is playing. By default the screen also comes back when a video ends. If you chose Loop or Hold and nothing is playing, hit the same pad again.
- **Video** has three settings. **Full** covers the screen. **Preview** plays in the bottom left corner, so you can keep using the MPC. **Off** shows nothing. None of them change your pads.
- **At the end** says what happens when a video is over: **Stop** gives the MPC's screen back, **Loop** plays it again, **Hold** keeps the last picture.
- **Clear all pads** needs a second tap.

Notes can come from pads, a recorded clip, another track or external gear, as with any instrument. The folder and the pads are saved with the project. If a file has moved, its pad says "File not found" and the others keep working. MPC Tube also looks for it by name in the folder you're using.

**Where the copies go:** `MPC Tube/Ready` on the internal drive, or on the drive the plugin is on if there's no internal one. Your own files are never changed. When the copies pass 20 GB, or the drive has less than 2 GB left, the ones used longest ago are deleted. You can delete the folder yourself at any time: copies are made again when they're needed.

## Build and test

```sh
plugin/build.sh            # makes "plugin/build/Slow Ops - VST - MPC Tube". Installs nothing
plugin/tests/check.sh      # our tests, the SDK's simulated MPC, its validator and its page preview, about 30 seconds
```

It needs Akai's plugin SDK next to this project as `../mpc-chess` (or set `MPC_SDK`), and the [Neon Night](../clips/neon-night) clip. To redraw the pages after changing `ui/page.html`, `ui/layout.json` or the theme, run `plugin/build.sh --art` (needs Chrome and puppeteer-core).

## How it works

- `src/MPCTube.cpp` holds the pads and saves them. Its audio code only writes to shared memory.
- `src/StageLink.h` starts the video program from `Content/`, restarts it if it crashes (three tries), and stops it when the plugin is removed. If the MPC app itself dies, the video program notices and leaves too.
- `src/tube_link.h` is the shared memory they talk through. `src/look.h` is how one pad's video looks.
- `../player/src/stage.c` is the video program. `library.c` handles folders and copies, `ready.c` makes a copy, `voice.c` unpacks pictures in time and `mixer.c` draws them. On the MPC it writes a short log to `/tmp/mpc-tube.log`.

**Ready copies.** Ordinary videos only store a full picture now and then, so starting in the middle or playing backwards means decoding everything in between. A copy has only full pictures, already the right size and turned for that MPC's screen.

**The fast cut.** Switching the screen to a new picture means waiting for a refresh, or two when the MPC is drawing as well. So when a video is already up, the first picture of the new one is painted straight over the one on screen. That can tear for one refresh.

## Test results

**Version 0.2, on the MPC Live III with a pretend screen, 2026-12-23:** 28 hits, 138 frames, none dropped. The very first hit on a brand-new pad took 35 to 41 ms, because its pictures weren't unpacked yet. Every other cut took 25 ms or less.

**Version 0.1, on the MPC XL, 2026-12-23,** playing the built-in scenes in one session of about six hours, most of it idle:

| | |
|---|---|
| Hits | 527. 511 reached the screen, and 16 were replaced by a newer note first |
| Note to picture, video already up | 9.8 ms on average, 95% within 17.3 ms, 18.4 ms at worst (489 hits) |
| Note to picture, over the MPC's screen | 10.7 ms on average, 95% within 18.1 ms, 30.7 ms at worst (22 hits) |
| Frames | 4,061 shown, 4 dropped |
| Loading the clip | 1.4 s |
| Waiting for a note, no video up | About 4% of one small core |
| Closing | The video program left, and the MPC app kept running without a restart |

Times start when the plugin gets the note, so they leave out the time from finger to plugin. With a video already up, the end point is worked out from the screen's refresh, not filmed.

## Limits of this version

- Every pad plays its whole video, at normal speed and as filmed. Settings for each pad come next.
- One MPC Tube at a time. A second one says "Already on another track" and takes over when the first is removed.
- Only 64-bit MPCs, and only the XL and Live III have been tried. On 32-bit models the page says it needs a 64-bit MPC.
- iPhone HDR videos may look a bit flat.
- Velocity is ignored, and videos play without their sound.

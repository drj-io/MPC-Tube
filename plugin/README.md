# The MPC Tube plugin

An instrument for the MPC. Put it on a plugin track, hit a pad, and a video covers the screen. It makes no sound.

**Status, 2026-12-23:** runs on an MPC XL. Not tried on a Live III.

## Playing it

- **First time:** hit any four pads. Each new note gets the next scene: Night Drive, Mirror Ball, Levels, Tunnel. It doesn't matter which notes your pads send.
- **Change a pad:** tap a scene, then hit the pad you want. Tap the scene again to cancel.
- **Get the MPC's screen back:** press STOP while the sequence is playing. By default the screen also comes back by itself when a scene ends. If you chose Loop it or Hold it and nothing is playing, hit the same pad again.
- **Video on/off** turns the pictures off without touching your pads.

Notes can come from pads, a recorded clip, another track or external gear, as with any instrument. The pads you set are saved with the project.

## Build and test

```sh
plugin/build.sh           # makes "plugin/build/Slow Ops - VST - MPC Tube". Installs nothing
plugin/tests/test.sh      # plays the real plugin and video program together on this Mac, about 30 seconds
```

It needs Akai's plugin SDK next to this project as `../mpc-chess` (or set `MPC_SDK`), and the converted [Neon Night](../clips/neon-night) clip. To redraw the page after changing `ui/page.html`, `ui/layout.json` or the theme, run `plugin/build.sh --art` (needs Chrome and puppeteer-core).

## How it works

- `src/MPCTube.cpp` turns notes into scenes. Its audio code only writes to shared memory.
- `src/StageLink.h` starts the video program from `Content/`, restarts it if it crashes (three tries), and stops it when the plugin is removed. If the MPC app itself dies, the video program notices and leaves too.
- `../player/src/stage.c` is the video program. It unpacks the clip into memory (369 MB), then waits for notes. On the MPC it writes a short log to `/tmp/mpc-tube.log`.
- `src/tube_link.h` is the shared memory they talk through.

**The fast cut.** Switching the screen to a new picture means waiting for a refresh, or two when the MPC is drawing as well. So when a video is already up, the first picture of the new scene is painted straight over the one on screen. That can tear for one refresh.

## Test results

On the MPC XL, 2026-12-23, playing the built-in scenes in one session of about six hours, most of it idle:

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

On a Mac with a pretend 56.5 Hz screen, 2026-12-22. Real times on the MPC will differ.

| | |
|---|---|
| Hits | 30, each showing exactly the first picture of its scene |
| Note to picture, video already up | About 10 ms on average, 18 ms at worst, over four runs |
| Frames | 178 shown in the last run, 0 dropped |
| The SDK's simulated MPC | Passed. One warning, that the plugin is silent, which it's meant to be |
| Scene end, STOP, same pad again, Video off | The MPC's screen came back each time |
| Crash, removal, a second copy, the MPC app dying | The video program recovers or leaves, as it should |

## Limits of this version

- Four built-in scenes. You can't load your own videos yet.
- One MPC Tube at a time. A second one says "Already on another track" and takes over when the first is removed.
- Only 64-bit MPCs, and so far only the XL has shown our video at all. On 32-bit models the page says it needs a 64-bit MPC.
- Velocity and note length are ignored.

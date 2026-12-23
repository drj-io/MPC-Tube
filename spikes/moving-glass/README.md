# moving-glass

Loops 48 ready-made frames on a spare display layer of a running MPC, stepping up the frame rate. Nothing is installed and the MPC app isn't restarted.

**Result, MPC XL, 2026-12-22: smooth at 30 fps with the MPC idle.** With the MPC busy it drops about 5% of frames; see the third run.

| Stage | Shown | Dropped |
|---|---|---|
| 5 fps, 10 s | 50 | 0 |
| 10 fps, 10 s | 100 | 0 |
| 15 fps, 10 s | 150 | 0 |
| 30 fps, 30 s | 900 | 0 |

- Copying a frame took 0.7 ms on average, 1.3 ms at worst.
- Each update waited about 9 ms for the screen, 18 ms at worst, which is one refresh.
- The audio stream never restarted and ran at its normal rate. That rules out a stream restart, not every possible click. Nobody was listening for one.
- No kernel messages, and no display or audio errors in the MPC's log.

## Second run: meant to be the busy test, but it doesn't count

The same day we ran 30 fps for 45 seconds while someone was meant to be using the MPC. All 1,350 frames were shown and the audio stream never restarted. But the MPC redrew its own screen zero times, so nothing competed with the video. Either nobody was using it, or its screen had stopped updating. The screen was checked at the device afterwards and worked normally, so most likely nobody was switching screens.

`loop watch` was added because of this. It holds the video back until the MPC's own screen has been seen changing.

## Third run: the busy test

**Result, MPC XL, 2026-12-22: it holds up, with some dropped frames.** Someone switched screens on the MPC with music playing.

| 30 fps, 15 s each | Shown | Dropped | Slowest update | MPC redraws seen |
|---|---|---|---|---|
| First | 439 | 11 (2.4%) | 34 ms | 93 |
| Second | 432 | 18 (4.0%) | 35 ms | 251 |
| Third | 415 | 35 (7.8%) | 34 ms | 275 |

- 64 of 1,350 frames were dropped, 4.7%. More MPC redraws went with more drops. We look for a redraw once per video frame, so the real number may be higher.
- The slowest updates took two screen refreshes instead of one. Probably ours were waiting behind the MPC's.
- This test program waits for each update before it prepares the next frame, so one slow update can cost a frame. Handing updates to their own thread should help. That isn't tested.
- The person at the MPC said the music still sounded good. The audio stream never restarted and ran at its normal rate.
- The MPC app kept running, logged nothing, and redrew its screen normally after the video ended.

## What this doesn't prove

- **Real video.** The frames were already unpacked in memory. Nothing was decoded from an MP4.
- Pad timing, which nobody has measured. Also long runs, heavy projects and the Live III.

The MPC app also logged that it was lowering its own memory limit around the time we loaded our 197 MB of frames. It may be reacting to free memory, which matters more on the 8 GB Live III.

## Run it again

Save the project first. Build with the same zig command as [hello-glass](../hello-glass/README.md).

```sh
# Frames: 1280x800 pictures, turned 90 degrees clockwise, back to back
ffmpeg -i f/%03d.png -vf transpose=1 -f rawvideo -pix_fmt bgr0 film.raw

# On the MPC. 'dry' rehearses without touching the screen
# 'watch' waits for the MPC to redraw its own screen: 3 times within 40 seconds here
./loop watch 3 40
./loop dry  PID 48 30:5 < film.raw
./loop show PID 48 5:10 10:10 15:10 30:30 < film.raw
```

It stops by itself on a display error, on an update slower than 250 ms, or if the MPC app goes away. In our run, a separate script also watched the logs and the audio stream.

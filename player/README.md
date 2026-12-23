# mpctube-player

Loops one MP4 on the MPC's screen, over the running MPC app. It's a single file with everything built in. Nothing is installed, and the MPC app isn't restarted.

It can't be triggered by notes yet. That's the next milestone in the [roadmap](../docs/roadmap.md).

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

## How it works

- One thread decodes ahead into a pool of eight pictures, and another shows each one when it's due. A slow screen update uses up the pool instead of costing a frame.
- It runs on processor cores 0 to 2. On the XL, the MPC app keeps MIDI on core 3 and audio on cores 4 to 7.
- `src/display.c` borrows the MPC app's display connection for one thing only: switching our layer. Our pictures belong to our own process.

## Results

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

FFmpeg is under the LGPL 2.1 or later. Sharing the built player with others means following its terms. `build.sh` checks the download against a fixed checksum, but that checksum came from our own first download, not from a signature check.

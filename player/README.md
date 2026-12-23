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

**Not tested with the MPC busy.** It redrew its own screen zero times during that run. The earlier test program dropped 4.7% of frames when someone was switching screens, and this player is built to avoid that, but it hasn't been proven. Also untested: real camera footage, which is harder to decode than flat artwork, long runs, and the Live III.

FFmpeg is under the LGPL 2.1 or later. Sharing the built player with others means following its terms. `build.sh` checks the download against a fixed checksum, but that checksum came from our own first download, not from a signature check.

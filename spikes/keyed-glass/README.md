# keyed-glass: mixing videos over the MPC's own screen

Answers the questions behind loading your own videos: can the MPC make ready copies, mix two videos, and let its own screen show through?

**Run on the MPC Live III, 2026-12-23**, with the MPC app running and idle, on processor cores 0 to 2. Not run on the XL, which has the same processor. The clips were computer-made: a green-screen loop, a grainy 1080p clip, and an upright 4K HEVC clip like a phone's.

## On the screen

| Test | Shown | Dropped | Unpack | Mix | Slowest picture |
|---|---|---|---|---|---|
| Keyed video, see-through to the MPC's screen, 8 s | 240 | 0 | 5.9 ms | 4.9 ms | 39.3 ms |
| Keyed video over a second video, 8 s | 240 | 0 | 8.0 ms | 5.8 ms | 34.8 ms |
| A small window, 6 s | 180 | 0 | 5.9 ms | 0.6 ms | 23.7 ms |

"Slowest" includes waiting for the screen to refresh. The MPC app kept running. Killing the test mid-picture removed the picture straight away, without any help from us.

**Checked by eye** the same day by the person at the MPC: the picture is the right way up, and the MPC's screen looks clean around the keyed video.

## Mixing cost, on three small cores

| One video | | Two videos | |
|---|---|---|---|
| As it is | 0.5 ms | Keyed over a second video | 5.7 ms |
| Recolored (After Dark) | 1.6 ms | Zoomed, recolored and keyed | 13.6 ms |
| Zoomed 130% | 3.9 ms | The same, see-through | 16.0 ms |
| Keyed over a color | 2.2 ms | | |
| Keyed over the MPC | 4.8 ms | | |

## Making ready copies

| Clip | Speed | So a 30-second clip takes |
|---|---|---|
| 1280 x 800 H.264 | 66 pictures a second | About 14 s |
| 1080p H.264, 12 Mbit/s | 27 a second | About 33 s |
| 4K HEVC 10-bit, 25 Mbit/s | 6 a second | About 2.5 minutes |

They came to 38 to 76 KB a picture, or about 1 to 2 MB for each second of video.

## Learned

- The panel is mounted the other way round on the Live III. `/proc/device-tree/dsi@*/panel@0/rotation` says 270 there, so videos need three quarter turns clockwise. The XL needs one.
- FFmpeg's scaler goes through RGB when it also converts colors. Doing the color math ourselves (`ready.c`, `tint_rows`) made 1080p copies more than twice as fast.

## Run it

`bench.c` explains its commands. It uses the real code in `player/src`, so build it with `ready.c`, `mixer.c` and `display.c`.

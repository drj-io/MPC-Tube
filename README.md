<p align="center"><img src="brand/logo.svg" width="380" alt="MPC Tube"></p>

**Play videos on your MPC's screen like you play samples.** Put an MP4 on a pad, hit the pad, and the video is on the MPC's own screen, with its own sound coming out of the MPC's mixer. Hit another pad and it cuts.

## What it does

MPC Tube is an instrument plugin for MPC standalone. It turns the MPC's screen into something you play with your hands.

Every pad holds one video and its own settings: where it starts and stops, how fast it runs, which way round, how it loops, how it is coloured and keyed, and how loud it is. Hitting the pad plays it. Hitting another cuts to that one. Two can be on screen at once, layered or keyed over each other.

The notes can come from anywhere a note comes from: your fingers on the pads, a recorded clip, another track, or external MIDI gear. Record the hits into a sequence and the visuals replay with the song, the same every time.

It is not a video editor and not a media player. There is no timeline and no play button.

## Who it's for

- **Playing live**, with the MPC facing the room or a camera, so the screen performs with you.
- **Making beat videos** in one take, with the visuals already in time, instead of editing them in afterwards.
- **Visual sampling**: chop one video across sixteen pads and rearrange it like a break.
- **Setting a mood**: a slow loop running on the screen while you play over it.

If you want to cut video to picture on a timeline, use a video editor. This is for performing.

## Features

**Playing**
- One video per pad, across all eight banks, lined up with a drum program's pads
- Four ways to play: **One shot**, **Loop**, **Freeze** (holds the last picture) and **While held**
- **Start** and **Stop** trim the clip, a picture at a time
- **Speed** from 25% to 400%, or tune it by semitones and cents — the same control in sampler units, with the picture following
- **Direction**: forwards, backwards, or bounce there and back
- **Loops**: 1 to 99 times or endless, and a **Loop length** so a repeat can be a piece at the end of the trim rather than all of it
- An **All stop** pad, so a pad or a sequence can clear the screen like STOP does

**Sound**
- A clip's own sound plays through the plugin's own track, so the MPC's mixer gives you level, inserts, sends, routing and recording with nothing more to set up
- A level for each pad and one over all of them
- Once a pad is sounding, its pictures follow the sound, so the two can't drift apart

**Look**
- **Fit**, mirror, flip, invert, colour, **Hue**, and a fade to the plugin's own plum and pink
- **Zoom** in and drag to choose which part you see
- Layers 1 to 9, and mute groups so chosen pads cut each other off
- A **key** that makes green, blue, black or white see-through, or **Luma** keying by brightness with its own range and soft edge
- **Behind**: what shows where nothing covers the screen — the MPC's own screen, or black, white or pink

**Getting videos on**
- Four built-in scenes to play with before you choose a folder
- Point it at any folder on any drive and tap a video onto a pad
- **Download from YouTube**: scan a code on the MPC's screen with your phone, paste a link, and the video lands in the folder
- A preview window in any corner of the screen, so you can keep using the MPC while a video plays
- Preview a pad without hitting it
- A dice that rolls every setting on a page, and **Undo** for up to 256 pads

## Limitations

- **Two videos on screen at once**, at most. A third replaces the oldest.
- **One MPC Tube at a time.** A second one says so and takes over when the first is removed.
- **64-bit MPCs only.** Tried on the MPC XL and the MPC Live III. On a 32-bit model the page says it needs a 64-bit MPC.
- **The MPC's screen is the stage.** There is no HDMI or projector output.
- **How hard you hit makes no difference.** Velocity is ignored.
- **Videos are converted before they play.** The first time a video goes on a pad, MPC Tube makes its own copy, which takes a while for a long or high-resolution clip. The pad shows how far along it is.
- **It plays** MP4, MOV and M4V with H.264, HEVC, ProRes or MPEG-4 video. Subfolders are not searched.
- **Downloads** are one video at a time up to 15 minutes, up to 1080p. Playlists, live streams and anything needing a sign-in don't work. YouTube only allows downloads with permission — use your own videos, or ones you're cleared to use.
- **iPhone HDR videos** may look a bit flat.
- **It takes 56 MB** on the drive, 39 MB of which is yt-dlp. Downloading adds roughly 100 MB of memory while it runs.

It is a working prototype, not a finished product.

## Installation

**There is no download yet.** No release has been published, so for now installing means building it yourself, and that
needs more than a clone:

- Akai's plugin SDK beside this project as `../mpc-chess` (or `MPC_SDK` pointing at it)
- The two bundled clips, which are not in git. Render them first with `node clips/neon-night/render.mjs` and
  `node clips/loading/render.mjs`, which need Google Chrome, ffmpeg and `puppeteer-core`
- A Mac

Then:

```sh
plugin/build.sh
```

That writes `plugin/build/Slow Ops - VST - MPC Tube/`, and installs nothing. To put it on the MPC:

1. **Copy that whole folder** into a folder named exactly `VST2 Plugins` at the top level of a USB drive, an SD card, or the MPC's internal drive. Create `VST2 Plugins` if it isn't there. You should end up with `<drive>/VST2 Plugins/Slow Ops - VST - MPC Tube/plugin.json`. Keep the folder name exactly as it is — the MPC uses it to find the plugin.
2. **On the MPC**, open **Preferences → Enhancements (Beta)** and switch on both **Enable Enhancements** and **External Plugin Support**. Plug the drive in, or restart the MPC if the plugin doesn't appear.
3. **Create a Plugin program**, pick **MPC Tube** from **External Plugins**, and play it from the pads.

To remove it, delete the folder from `VST2 Plugins`.

## Licensing and credits

MPC Tube's own code is MIT, in [LICENSE](LICENSE). It carries FFmpeg (LGPL 2.1 or later), yt-dlp and QuickJS-ng, whose notices ship inside the plugin in `player/licenses.txt`. The bundled fonts are under the SIL Open Font License.

This is an independent project, not made or endorsed by Akai Professional or inMusic.

---

Using it day to day is in the [plugin manual](plugin/README.md). If you want to work on it, start with [docs/architecture.md](docs/architecture.md).

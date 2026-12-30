<p align="center"><img src="brand/logo.svg" width="380" alt="MPC Tube"></p>

**Play videos on your MPC's screen like you play samples.** Every note is a different MP4, with its own settings and effects. Hit a pad, get a picture, and its sound out of the MPC's own mixer.

Notes can come from the pads, external MIDI gear, recorded clips, or another track.

> **Status: working prototype.** The [instrument plugin](plugin/README.md) runs on an MPC XL and cuts between four built-in scenes in about 10 ms. On an MPC Live III it also plays your own videos, each pad with its own settings, two at a time. See the [roadmap](docs/roadmap.md).

## Start here

| | |
|---|---|
| [Vision](docs/vision.md) | What it is, who it's for, and what it feels like to play |
| [Scenes and notes](docs/scenes.md) | How one note becomes one video, setting by setting |
| [Effects](docs/effects.md) | The effects list, in build order |
| [Architecture](docs/architecture.md) | How it should work inside the MPC, with what's proven and what isn't |
| [Roadmap](docs/roadmap.md) | Milestones, pass marks and open questions |
| [Player](player/README.md) | The programs that play an MP4 on the screen, looped or from pads, and how to run them |
| [Plugin](plugin/README.md) | The MPC instrument: how to play it, build it and test it |
| [Style guide](style-guide/index.html) | Open it in a browser. The mock screen is playable |

## The look

It's called **After Dark**: hot pink neon on midnight plum, one hot thing per screen. Every color lives in [theme/tokens.json](theme/tokens.json).

```sh
node theme/build.mjs          # rebuild CSS, logo, icon and VS Code theme from the tokens
node theme/build.mjs --check  # fail if anything is out of date or unreadable
scripts/install-theme         # rebuild, then install the VS Code theme
```

You need Node. Installing the theme also needs the `code` command, and downloads Microsoft's `vsce` packager through `npx`.

## Good to know

- Target devices are the MPC XL first, then the MPC Live III.
- The bundled fonts (Mr Dafoe, Outfit, JetBrains Mono) are under the SIL Open Font License. The licenses are in `brand/fonts`.
- The plugin carries FFmpeg (LGPL 2.1 or later), yt-dlp and QuickJS-ng. Their notices are in [player/licenses.txt](player/licenses.txt), which ships inside the plugin.
- MPC Tube's own code is under the MIT license, in [LICENSE](LICENSE). The programs it carries keep their own, see above.
- This is an independent project, not made or endorsed by Akai Professional or inMusic.

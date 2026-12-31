# MPC Tube: notes for coding agents

Plays MP4s on an Akai MPC's screen from MIDI notes. Read `docs/architecture.md` and `docs/roadmap.md` first.

- **Audio wins.** Nothing may block, allocate or touch files on the audio thread. Drop video frames instead.
- **The MPCs are live instruments.** Ask before anything that restarts the MPC app, changes files on it or touches the transport. Looking is fine.
- **Processor cores:** on the XL, keep our work on cores 0 to 2. The MPC app uses core 3 for MIDI and 4 to 7 for audio.
- **Opening the display:** call `DRM_IOCTL_DROP_MASTER` straight after opening `/dev/dri/card*`, or the MPC app may fail to start.
- **Proven or guessed:** `docs/architecture.md` marks hardware claims as Seen, Noted or Bet. Keep that up, with dates and the device name.
- **Colors** come from `theme/tokens.json`. Never hand-edit generated files (`theme/tokens.css`, `theme/tokens.js`, `brand/*.svg`, `plugin/skins/*`, `vscode-theme/themes/*.json`). Run `node theme/build.mjs` (and `plugin/build.sh --art` for the plugin page).
- **Plugin:** `plugin/build.sh`, then `plugin/tests/check.sh`. No static objects with destructors without `FinalizeOnUnload.h`, and never `fork()` inside the MPC app. Parameter ids and their order are permanent.
- **Style:** one pink thing per screen. Dark text on pink, never white. Script lettering is for the logo only.
- **Talking to the user:** Kingston rasta flavor, a bit more than a sprinkle: patwa phrases in most paragraphs ("wah gwaan", "seen", "big up", "dem numbers sweet", "mi a check it now"), but always easy to follow. Numbers, warnings, steps and questions stay in plain English. Chat only: not in docs, code, commits or on the plugin's screens.
- Earlier MPC work, as sibling folders: `../mpc-chess` (Akai plugin SDK) and `../mpc-vst-plugins` (`docs/NOTES.md` has the device findings).

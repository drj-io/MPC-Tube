# MPC Tube: notes for coding agents

Plays MP4s on an Akai MPC's screen from MIDI notes. Read `docs/architecture.md` and `docs/roadmap.md` first.

- **Audio wins.** Nothing may block, allocate or touch files on the audio thread. Drop video frames instead.
- **The MPCs are live instruments.** Ask before anything that restarts the MPC app, changes files on it or touches the transport. Looking is fine.
- **Processor cores:** on the XL, keep our work on cores 0 to 2. The MPC app uses core 3 for MIDI and 4 to 7 for audio.
- **Opening the display:** call `DRM_IOCTL_DROP_MASTER` straight after opening `/dev/dri/card*`, or the MPC app may fail to start.
- **Proven or guessed:** `docs/architecture.md` marks hardware claims as Seen, Noted or Bet. Keep that up, with dates and the device name.
- **Colors** come from `theme/tokens.json`. Never hand-edit generated files (`theme/tokens.css`, `theme/tokens.js`, `brand/*.svg`, `vscode-theme/themes/*.json`). Run `node theme/build.mjs`.
- **Style:** one pink thing per screen. Dark text on pink, never white. Script lettering is for the logo only.
- Earlier MPC work, as sibling folders: `../mpc-chess` (Akai plugin SDK) and `../mpc-vst-plugins` (`docs/NOTES.md` has the device findings).

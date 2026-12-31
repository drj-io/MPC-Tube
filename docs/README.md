# MPC Tube docs

Start with the [README](../README.md) if you want to use MPC Tube, or the [plugin manual](../plugin/README.md) if you
are already playing it.

These are the working notes behind it.

| | |
|---|---|
| [architecture.md](architecture.md) | How it works inside the MPC, and which hardware claims are proven |
| [roadmap.md](roadmap.md) | What is next, and the open questions |
| [history.md](history.md) | Every version, and what was seen working on a real device |
| [vision.md](vision.md) | What it is for and what it should feel like to play |
| [scenes.md](scenes.md) | The original design for a note and its settings. A plan, not a feature list |
| [effects.md](effects.md) | The effects we would like, in build order. A plan, not a feature list |

The look is **After Dark**: hot pink neon on midnight plum, one hot thing per screen. Every colour lives in
[theme/tokens.json](../theme/tokens.json). Never hand-edit a generated file; rebuild it instead. Needs Node, and
installing the VS Code theme also needs the `code` command and downloads Microsoft's `vsce` through `npx`.

```sh
node theme/build.mjs          # rebuild CSS, logo, icon and VS Code theme from the tokens
node theme/build.mjs --check  # fail if anything is out of date or unreadable
scripts/install-theme         # rebuild, then install the VS Code theme
plugin/build.sh --art         # redraw the plugin's pages as well
```

The [style guide](../style-guide/index.html) opens in a browser, and its mock MPC screen is playable.

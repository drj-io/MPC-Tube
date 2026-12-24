#!/bin/sh
# Builds the MPC Tube plugin folder on a Mac: "build/Slow Ops - VST - MPC Tube". Installs nothing.
#   plugin/build.sh          everything
#   plugin/build.sh --art    redraw the page first (needs Chrome, ffmpeg and PUPPETEER_FROM; see ui/art.mjs)
# MPC_SDK: Akai's plugin SDK, set up once so it has its own zig. Default: ../mpc-chess, next to this project.
set -e
cd "$(dirname "$0")"
SDK=${MPC_SDK:-$PWD/../../mpc-chess}
PY=$SDK/.venv/bin/python; [ -x "$PY" ] || PY=python3
[ -f "$SDK/tools/build.py" ] || { echo "Akai's plugin SDK isn't at $SDK. Set MPC_SDK" >&2; exit 1; }
ZIG=${ZIG:-$(ls "$SDK"/.sdk-tools/zigenv/lib/python3*/site-packages/ziglang/zig 2>/dev/null | head -1)}
CLIP=../clips/neon-night/neon-night.mpc.mp4
[ -f "$CLIP" ] || { echo "$CLIP is missing. See clips/neon-night/render.mjs and player/convert.sh" >&2; exit 1; }
ZIG="$ZIG" ../player/build.sh >/dev/null
mkdir -p Content
cp ../player/.build/mpctube-stage Content/mpctube-stage
cp "$CLIP" Content/neon-night.mp4
"$PY" "$SDK/tools/build.py" . --target native >/dev/null
[ "$1" = --art ] && node ui/art.mjs
"$PY" ui/make_skin.py "$SDK"
"$PY" "$SDK/tools/build.py" .

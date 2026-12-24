#!/bin/sh
# Tests the plugin and its video program together on this Mac, with a pretend screen. Run plugin/build.sh first.
# Needs Homebrew's ffmpeg for its libraries (FFMPEG=/path to use another).
set -e
cd "$(dirname "$0")/.."
SDK=${MPC_SDK:-$PWD/../../mpc-chess}; FF=${FFMPEG:-/opt/homebrew/opt/ffmpeg}
B=$PWD/build/test; OUT=$B/out
rm -rf "$B"; mkdir -p "$OUT" "$B/Content"
P=../player/src
cc -O2 -Wall -Wextra -Wno-deprecated-declarations -I"$FF/include" -Isrc -o "$B/Content/mpctube-stage" $P/stage.c $P/display.c $P/film.c -L"$FF/lib" -lavformat -lavcodec -lavutil &
c++ -std=c++17 -O2 -I"$SDK/framework" -Isrc -o "$B/pads_test" tests/pads_test.cpp &
cp Content/neon-night.mp4 "$B/Content/"
wait
MPC_PLUGIN_FOLDER=$B MPCTUBE_DRY=$OUT "$B/pads_test" "$PWD/build/native/mpc-tube.dylib" || { c=$?; [ $c = 137 ] || exit $c; }
sleep 0.5
if pgrep -f "$B/Content/neon-night.mp4" >/dev/null; then echo "FAIL  the video program outlived the MPC app"; exit 1; fi
echo "ok    the video program leaves when the MPC app dies"
# Is the picture on screen after each hit really the first picture of that scene?
ffmpeg -v error -y -i Content/neon-night.mp4 -vf "select='not(mod(n,60))'" -fps_mode passthrough -f rawvideo -pix_fmt yuv420p "$B/first.yuv"
N=0
for f in "$OUT"/hit-*.gray; do
  s=${f##*scene-}; s=${s%.gray}
  dd if="$B/first.yuv" bs=512000 skip=$(((s-1)*3)) count=2 2>/dev/null | cmp -s - "$f" || { echo "FAIL  wrong picture: $f"; exit 1; }
  N=$((N+1))
done
echo "ok    the right picture after every hit ($N pictures compared)"
if grep -hE "failed|bad|can.t" "$OUT"/stage-*.log; then exit 1; fi
cat $(ls -tr "$OUT"/stage-*.log | head -1)

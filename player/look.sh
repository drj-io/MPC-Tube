#!/bin/sh
# Saves what a person sees on an MPC's screen right now, video layer included, as a PNG on this computer.
#   player/look.sh OUT.png [HOST]        HOST: mpc-live-iii.local (the default) or mpc-xl.local
# It only looks at the display. It does put one small program, mpctube-look, in the MPC's /tmp (gone after a restart).
# Build first: player/build.sh (or plugin/build.sh, which runs it).
set -e
out=${1:?where to save the picture, such as /tmp/screen.png}; host=root@${2:-mpc-live-iii.local}
here=$(cd "$(dirname "$0")" && pwd); tool=$here/.build/mpctube-look
[ -f "$tool" ] || { echo "no $tool: run player/build.sh first" >&2; exit 1; }
sum=$(md5 -q "$tool" 2>/dev/null || md5sum < "$tool" | cut -d" " -f1)
ssh -n -o ConnectTimeout=8 "$host" "[ \"\$(md5sum < /tmp/mpctube-look 2>/dev/null | cut -d' ' -f1)\" = $sum ]" || scp -q "$tool" "$host:/tmp/mpctube-look"
ssh -n -o ConnectTimeout=8 "$host" '/tmp/mpctube-look /tmp/mpctube-look.png >&2 && cat /tmp/mpctube-look.png; rm -f /tmp/mpctube-look.png' > "$out"
[ -s "$out" ] || { echo "no picture came back" >&2; exit 1; }

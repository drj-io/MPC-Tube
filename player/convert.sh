#!/bin/sh
# Turns any video into one the MPC player likes: 1280x800, turned the way the MPC XL draws its screen, 30 fps, no sound,
# and a full frame every 10 so it can start anywhere quickly. Needs ffmpeg.
# Usage: player/convert.sh input.mp4 output.mp4
set -e
[ $# = 2 ] || { echo "usage: $0 input output.mp4" >&2; exit 2; }
exec ffmpeg -hide_banner -v error -y -i "$1" -an -sn -map_metadata -1 \
  -vf "scale=1280:800:force_original_aspect_ratio=increase:out_color_matrix=bt601:out_range=tv,crop=1280:800,transpose=1,fps=30,format=yuv420p" \
  -c:v libx264 -preset slow -crf 18 -profile:v high -g 10 -sc_threshold 0 -bf 0 -refs 2 \
  -colorspace smpte170m -color_primaries bt709 -color_trc bt709 -color_range tv -movflags +faststart "$2"

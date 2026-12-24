#!/bin/sh
# Builds the player programs for the 64-bit MPCs (XL, Live III) on a Mac, each as one self-contained file.
# Needs zig 0.17: set ZIG, or have it on the PATH. The first run downloads and builds FFmpeg (only the parts that read MP4 and MOV and make ready copies).
set -e
cd "$(dirname "$0")"
V=9.0.1
SHA=cf38e0e28c7e5605942c4a77755349b0145804a397af37eb1fb4c77cb237f635
ZIG=${ZIG:-zig}
command -v "$ZIG" >/dev/null || { echo "zig not found. Set ZIG=/path/to/zig" >&2; exit 1; }
B=$PWD/.build; T="-target aarch64-linux-musl -mcpu=cortex_a55"
mkdir -p "$B/bin"
if [ ! -f "$B/ff/lib/libswscale.a" ]; then
  [ -f "$B/ffmpeg.tar.xz" ] || curl -fL -o "$B/ffmpeg.tar.xz" "https://ffmpeg.org/releases/ffmpeg-$V.tar.xz"
  echo "$SHA  $B/ffmpeg.tar.xz" | shasum -a 256 -c -
  rm -rf "$B/src" "$B/obj"; mkdir -p "$B/src" "$B/obj"
  tar -xJf "$B/ffmpeg.tar.xz" -C "$B/src" --strip-components 1
  for t in ar ranlib; do printf '#!/bin/sh\nexec "%s" %s "$@"\n' "$ZIG" $t > "$B/bin/$t"; done
  printf '#!/bin/sh\nexec "%s" cc %s "$@"\n' "$ZIG" "$T" > "$B/bin/cc"
  chmod +x "$B/bin/"*
  (cd "$B/obj" && "$B/src/configure" --prefix="$B/ff" --enable-cross-compile --arch=aarch64 --target-os=linux \
    --cc="$B/bin/cc" --ar="$B/bin/ar" --ranlib="$B/bin/ranlib" --pkg-config=false --disable-stripping \
    --disable-everything --disable-autodetect --disable-programs --disable-doc --disable-avdevice --disable-avfilter \
    --disable-swresample --disable-network --disable-debug --enable-pic \
    --enable-decoder=h264,hevc,mjpeg,prores,mpeg4 --enable-parser=h264,hevc,mjpeg,mpeg4video --enable-encoder=mjpeg \
    --enable-demuxer=mov --enable-protocol=file \
    && make -j8 && make install)
fi
for p in player pads; do
  "$ZIG" cc $T -static -O3 -s -Wall -Wextra -Wno-deprecated-declarations -I"$B/ff/include" -o "$B/mpctube-$p" \
    src/$p.c src/display.c src/film.c src/midi.c -L"$B/ff/lib" -lavformat -lavcodec -lavutil -lm -lpthread
done
"$ZIG" cc $T -static -O3 -s -Wall -Wextra -Wno-deprecated-declarations -I"$B/ff/include" -I../plugin/src -o "$B/mpctube-stage" \
  src/stage.c src/display.c src/library.c src/voice.c src/ready.c src/mixer.c -L"$B/ff/lib" -lavformat -lavcodec -lswscale -lavutil -lm -lpthread
# A test tool, not part of the plugin: saves what the MPC's screen really shows, video layer included (see look.sh)
"$ZIG" cc $T -static -O2 -s -Wall -Wextra -o "$B/mpctube-look" src/look.c src/display.c
ls -l "$B/mpctube-stage" "$B/mpctube-player" "$B/mpctube-pads" "$B/mpctube-look"

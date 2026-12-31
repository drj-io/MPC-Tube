#!/bin/sh
# Tests the plugin and its video program together on this Mac, with a pretend screen. Run plugin/build.sh first.
# The parts run side by side, each with its own pretend screen. Needs Homebrew's ffmpeg (FFMPEG=/path to use another).
cd "$(dirname "$0")/.." || exit 1
SDK=${MPC_SDK:-$PWD/../../mpc-chess}; FF=${FFMPEG:-/opt/homebrew/opt/ffmpeg}
B=$PWD/build/test; P=../player/src
rm -rf "$B"; mkdir -p "$B/Content" "$B/drives/CARD/Videos/More" "$B/drives/CARD/Empty" "$B/drives/STICK"
cc -O2 -Wall -Wextra -Wno-deprecated-declarations -I"$FF/include" -Isrc -o "$B/Content/mpctube-stage" $P/stage.c $P/display.c $P/library.c $P/voice.c $P/ready.c $P/speaker.c $P/mixer.c $P/fetch.c $P/qrcodegen.c \
  -L"$FF/lib" -lavformat -lavcodec -lswscale -lswresample -lavutil & A1=$!
c++ -std=c++17 -O2 -I"$SDK/framework" -Isrc -o "$B/pads_test" tests/pads_test.cpp & A2=$!
cc -O2 -Wall -Wextra -Isrc -o "$B/colors" $P/../tests/colors.c $P/mixer.c -lm & A3=$!
cc -O2 -Wall -Wextra -Wno-deprecated-declarations -I"$FF/include" -Isrc -I$P -o "$B/sound_test" $P/../tests/sound_test.c $P/ready.c \
  -L"$FF/lib" -lavformat -lavcodec -lswscale -lswresample -lavutil -lm & A4=$!
sh ../player/page.sh "$B/page" && cc -O1 -g -fsanitize=address,undefined -Wall -Wextra -I"$B/page" -o "$B/Content/mpctube-get" $P/get.c || exit 1
# a pretend yt-dlp for the part "get". The real tests of the downloader are in player/tests/get_test.py
cat > "$B/Content/yt-dlp" <<'EOF'
#!/bin/sh
for a; do u=$a; done; v=${u#*v=}; f=$(cat "$(dirname "$0")/pretend"); n=$(wc -c < "$f")
say() { echo "TUBE 1 $1 not_live $2" >&2; }
case " $* " in *" ba["*) say 4096 "sound"; printf 'M4A!%.0s' $(seq 1 1024); exit 0;; esac  # the second pass asks for the sound on its own
case $v in
  good*) say $n "A very long title, longer than anything fits on the MPC"; cat "$f";;
  slow*) say $n "Slow one"; i=0; while [ $i -lt 40 ]; do dd if="$f" bs=$((n / 40 + 1)) skip=$i count=1 2>/dev/null; i=$((i + 1)); sleep .1; done;;
  forever*) say 100000000 "Forever"; exec /bin/sh -c 'while :; do echo xxxxxxxx; sleep .05; done' get/pretend-mark;;
  *) echo "ERROR: Video unavailable" >&2; exit 1;;
esac
EOF
chmod +x "$B/Content/yt-dlp"; cp /usr/bin/true "$B/Content/qjs"; echo 2026.12.12 > "$B/Content/yt-dlp.version"; echo "$B/Content/pretend.mp4" > "$B/Content/pretend"
cp Content/neon-night.mp4 Content/loading.mp4 "$B/Content/"
# test videos: a different picture each, so a wrong one can't pass
V=$B/drives/CARD/Videos
mk() { ffmpeg -v error -y -f lavfi -i "testsrc2=s=$2:r=$3:d=$4" -vf "$5,scale=out_color_matrix=bt709:out_range=tv,format=yuv420p" -colorspace bt709 -color_primaries bt709 -color_trc bt709 -color_range tv -c:v libx264 -preset ultrafast -crf 12 "$V/$1"; }
mk "clip 1.mp4" 1280x800 30 1 "hue=h=0" & mk "clip 2.mp4" 1280x800 30 1.5 "hflip" & mk "clip 10.mov" 640x400 25 1 "vflip" &
mk "Ünïversal vidéo with a really long file name.mp4" 1280x800 60 1 "transpose=1,scale=1280:800" &
# for sound_test: one video with sound in it, one with none, and one with its sound beside it the way a download leaves it
SND=$B/sound; mkdir -p "$SND"
ffmpeg -v error -y -f lavfi -i "testsrc2=s=640x400:r=25:d=2" -f lavfi -i "sine=frequency=440:sample_rate=44100:duration=2" -af "volume=4" -c:v libx264 -preset ultrafast -crf 20 -c:a aac -shortest "$SND/with sound.mp4" &
ffmpeg -v error -y -f lavfi -i "testsrc2=s=640x400:r=25:d=2" -an -c:v libx264 -preset ultrafast -crf 20 "$SND/silent.mp4" &
ffmpeg -v error -y -f lavfi -i "testsrc2=s=640x400:r=25:d=2" -an -c:v libx264 -preset ultrafast -crf 20 "$SND/downloaded.mp4" &
ffmpeg -v error -y -f lavfi -i "sine=frequency=880:sample_rate=44100:duration=2" -af "volume=4" -c:a aac "$SND/.downloaded.mp4.m4a" &
# for the part "sounding": a screen-sized clip with a tone in it, and the same with no sound at all
mkdir -p "$B/sounding/SCRATCH"
# its sound outlasts its pictures on purpose, so the clock holds to the last one
ffmpeg -v error -y -f lavfi -i "testsrc2=s=1280x800:r=30:d=1" -f lavfi -i "sine=frequency=440:sample_rate=44100:duration=1.3" -af "volume=4" \
  -vf "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p" -colorspace bt709 -color_primaries bt709 -color_trc bt709 -color_range tv \
  -c:v libx264 -preset ultrafast -crf 12 -c:a aac "$B/sounding/SCRATCH/tone.mp4" &
ffmpeg -v error -y -f lavfi -i "testsrc2=s=1280x800:r=30:d=1" -an -vf "hue=h=90,scale=out_color_matrix=bt709:out_range=tv,format=yuv420p" \
  -colorspace bt709 -color_primaries bt709 -color_trc bt709 -color_range tv -c:v libx264 -preset ultrafast -crf 12 "$B/sounding/SCRATCH/hush.mp4" &
S=$B/drives/STICK
mk "../../STICK/base.mp4" 1280x800 30 1 "null" &
ffmpeg -v error -y -f lavfi -i "color=c=0x10d030:s=1280x800:r=30:d=1" -vf "drawbox=x=400:y=200:w=480:h=400:color=white:t=fill,scale=out_color_matrix=bt709:out_range=tv,format=yuv420p" -colorspace bt709 -color_primaries bt709 -color_trc bt709 -color_range tv \
  -c:v libx264 -preset ultrafast -crf 12 "$S/key.mp4" &
wait $A1 && wait $A2 && wait $A3 && wait $A4 || exit 1
wait
for i in 3 4 5 6 7; do cp "$V/clip 1.mp4" "$V/clip $i.mp4"; done
cp "$V/clip 1.mp4" "$B/Content/pretend.mp4"   # its own: the part "folders" pulls the drive out
cp "$V/clip 1.mp4" "$V/More/inside.mp4"; echo "not a video" > "$V/broken.mp4"; echo x > "$V/._clip 1.mp4"; echo x > "$V/notes.txt"
export MPC_PLUGIN_FOLDER=$B MPCTUBE_CARD=$B/drives/CARD MPCTUBE_DRIVES=$B/drives/CARD:$B/drives/STICK
for t in scenes screen folders looks styles layers wheel tries loops loading get sounding old; do
  mkdir -p "$B/$t"; [ $t = folders ] && touch "$B/$t/listen"; [ $t = loading ] && echo 100 > "$B/$t/slow"
  if [ $t = folders ]; then # it pulls its drive out, so it gets one of its own
    mkdir "$B/own" && cp -R "$B/drives/CARD" "$B/drives/STICK" "$B/own/" && export MPCTUBE_CARD="$B/own/CARD" MPCTUBE_DRIVES="$B/own/CARD:$B/own/STICK"
  fi
  [ $t = get ] && mkdir -p "$B/get/SCRATCH" && cp "$V/clip 1.mp4" "$B/get/SCRATCH/" && export MPCTUBE_DRIVES="$B/get/SCRATCH"
  [ $t = sounding ] && export MPCTUBE_DRIVES="$B/sounding/SCRATCH"
  (MPCTUBE_DRY=$B/$t MPCTUBE_COPIES=$B/$t/copies "$B/pads_test" "$PWD/build/native/mpc-tube.dylib" $t > "$B/$t.txt" 2>&1; echo $? > "$B/$t.code") 2>/dev/null &
  export MPCTUBE_CARD=$B/drives/CARD MPCTUBE_DRIVES=$B/drives/CARD:$B/drives/STICK
done
python3 ../player/tests/get_test.py "$B/Content/mpctube-get" "$B/getter" "$B/Content/pretend.mp4" > "$B/getter.txt" 2>&1; GET=$?
wait
BAD=0
echo "--- the downloader by itself"; cat "$B/getter.txt"; [ $GET = 0 ] || BAD=1
if grep -lE "AddressSanitizer|runtime error" "$B"/getter/*/log "$B"/get/stage-*.log; then BAD=1; fi
# can a phone read the code on the MPC's screen? Shrunk to the size it has there, and the right way up
"$SDK/.venv/bin/python" ../player/tests/code.py "$B/get/code.gray" "$B/get/code.png" && SAW=$(swift ../player/tests/code.swift "$B/get/code.png"); WANT="http://$(sed -n 's/^address: //p' "$B/get.txt") upright"
if [ "$SAW" = "$WANT" ]; then echo "ok    a phone can read the code: $SAW"; else echo "FAIL  the code says '$SAW', not '$WANT'"; BAD=1; fi
"$B/colors" || BAD=1
"$B/sound_test" "$SND/with sound.mp4" "$SND/silent.mp4" "$SND/downloaded.mp4" "$SND" 2>&1 | grep -vE "Could not update timestamps" || BAD=1
if grep -h "the sound ring was short" "$B"/sounding/stage-*.log; then BAD=1; else echo "ok    the sound ring never ran short"; fi
grep -qE '^midi [0-9.]+: 9' "$B"/folders/stage-*.log || { echo "FAIL  listening heard no notes"; BAD=1; }
grep -q '^midi' "$B"/scenes/stage-*.log && { echo "FAIL  it listened without being asked"; BAD=1; }
for t in scenes screen folders looks styles layers wheel tries loops loading get sounding old; do
  echo "--- $t"; cat "$B/$t.txt"
  c=$(cat "$B/$t.code"); [ "$c" = 0 ] || { [ $t = old ] && [ "$c" = 137 ]; } || { echo "FAIL  $t stopped with $c"; BAD=1; }
done
echo "--- afterwards"
sleep 0.5
if pgrep -f "$B/Content/" >/dev/null; then echo "FAIL  the video program outlived the MPC app"; BAD=1; else echo "ok    the video program leaves when the MPC app dies"; fi
# Is the picture on screen after each hit really the first picture of that pad's video? Compared with ffmpeg's own version of it.
pic() { # hit file, video, frame, look
  p=gray; a=null
  case $1 in *.argb) p=bgra; a="scale=out_color_matrix=bt601:out_range=tv,format=yuv420p,extractplanes=y";; esac # a solid picture cut into a see-through buffer
  ffmpeg -hide_banner -f rawvideo -pix_fmt $p -s 800x1280 -i "$1" -i "$2" -frames:v 1 \
    -lavfi "[0]$a[a];[1]select=eq(n\,$3),setpts=0,${4:-null},scale=1280:800:out_color_matrix=bt601:out_range=tv,transpose=1,format=yuv420p,extractplanes=y[b];[a][b]psnr" -f null - 2>&1 | sed -n 's/.*average:\([0-9a-z]*\).*/\1/p'
}
N=0; LOW=999
judge() {
  case $1 in *.argb) python3 -c 'import sys; a = open(sys.argv[1], "rb").read()[3::4]; sys.exit(a != b"\xff" * len(a))' "$1" || { echo "FAIL  should be solid: $1"; BAD=1; };; esac
  r=$(pic "$1" "$2" "$3" "$4"); [ "$r" = inf ] && r=99; [ -n "$4" ] && printf "      %s %s: %s dB\n" "$(basename "$1" .gray)" "$4" "$r"; [ "${r:-0}" -ge 28 ] || { echo "FAIL  wrong picture ($r dB): $1"; BAD=1; }; N=$((N+1)); [ "${r:-0}" -lt $LOW ] && LOW=$r; }
for f in "$B"/scenes/hit-*.gray "$B"/screen/hit-*.gray; do
  case $f in *note-28.gray) s=0;; *note-33.gray) s=60;; *note-31.gray) s=120;; *) s=180;; esac
  judge "$f" Content/neon-night.mp4 $s
done
for f in "$B"/folders/hit-*.gray; do
  case $f in *note-38.gray) v="clip 2.mp4";; *) v="clip 1.mp4";; esac
  judge "$f" "$V/$v" 0
done
for f in "$B"/looks/hit-*.gray; do
  s=0; k=null
  case $f in *note-37.gray) k=hflip;; *note-38.gray) k=vflip;; *note-39.gray) k="scale=1280:800:out_color_matrix=bt601:out_range=tv,lutyuv=y=251-val";; *note-41.gray) s=15;; *note-42.gray) s=29;;
    *note-43.gray) k="crop=640:400:320:200";; *note-44.gray) k="crop=640:400:0:200";; *note-45.gray) k="crop=640:400:320:400";; *note-4[68].gray|*note-47.gray) continue;; esac
  echo "$f|$s|$k"
done > "$B/looks.list"
# every pad was hit once to select it, before its settings changed. The last picture of each is the one with its settings
for n in 36 37 38 39 40 41 42 43 44 45; do
  line=$(grep "note-$n.gray" "$B/looks.list" | sort | sed -n '$p'); [ -n "$line" ] || { echo "FAIL  no picture of pad $n"; BAD=1; continue; }
  f=${line%%|*}; rest=${line#*|}; judge "$f" "$V/clip 1.mp4" "${rest%%|*}" "${rest#*|}"
done
while IFS='|' read -r f k; do judge "$f" "$S/base.mp4" 0 "$k" </dev/null; done < "$B/layers/expected"
judge "$(ls "$B"/loops/hit-*-note-38.gray | sed -n '$p')" "$V/clip 1.mp4" 0   # a pad that bounces starts at its start
# Backwards with a loop length repeats the pictures at the end of what you see, so its marker is that far in from the
# trim's start, not from the stop. The last marker the part "loops" shows, against frame 8 of its thirty.
judge "$B/loops/peek.gray" "$V/clip 1.mp4" 8
# a pad hit while its video was loading shows the loading pictures, a few percent in. Once it's ready it plays its video
f=$(ls "$B"/loading/hit-*.gray 2>/dev/null | sed -n 1p); top=0; at=0
for n in 0 3 6 9 12 15 18 21 24 27 30; do r=$(pic "$f" Content/loading.mp4 $n); [ "$r" = inf ] && r=99; [ "${r:-0}" -gt $top ] && { top=$r; at=$n; }; done
printf "      the loading picture is most like the one for %s percent: %s dB\n" $at $top
if [ -n "$f" ]; then judge "$f" Content/loading.mp4 $at; judge "$(ls -tr "$B"/loading/hit-*.gray | sed -n '$p')" "$V/clip 1.mp4" 0; else echo "FAIL  no loading picture"; BAD=1; fi
# it was shown once: not while videos played, and not instead of a pad that was ready in the same moment
grep -q "7 hits, .* 1 shown as loading" "$B"/loading/stage-*.log || { echo "FAIL  the loading picture was shown when it shouldn't be, or not at all: $(grep -h 'hits,' "$B"/loading/stage-*.log)"; BAD=1; }
[ $N -ge 50 ] || { echo "FAIL  only $N pictures"; BAD=1; }
echo "      $N pictures compared, least alike $LOW dB (28 or more is the same picture)"
for t in scenes screen folders looks styles layers wheel tries loops loading get old; do sed "s/^/      $t: /" "$B/$t/mpc-tube.log" 2>/dev/null; cat "$B/$t"/stage-*.log | grep -E "hits,|cut while|first picture" | sed "s/^/      $t: /"; done
if grep -hE "failed|bad|can.t|differ" "$B"/*/stage-*.log; then BAD=1; fi
[ $BAD = 0 ] && echo "ALL GOOD" || { echo "SOMETHING FAILED"; exit 1; }

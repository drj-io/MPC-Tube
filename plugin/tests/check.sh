#!/bin/sh
# Everything there is to check without an MPC, side by side: our tests, the SDK's simulated MPC, its validator and its
# page preview. Run plugin/build.sh first. Pictures of the pages land in plugin/build/preview.
cd "$(dirname "$0")/.." || exit 1
SDK=${MPC_SDK:-$PWD/../../mpc-chess}; HERE=$PWD; O=$PWD/build/checks; mkdir -p "$O"
sh tests/test.sh > "$O/test.txt" 2>&1 & T=$!
"$SDK/.sdk-tools/host_sim" build/native/mpc-tube.dylib test --seconds 1 > "$O/sim.txt" 2>&1 & S=$!
"$SDK/.venv/bin/python" "$SDK/tools/validate.py" "build/Slow Ops - VST - MPC Tube" > "$O/validate.txt" 2>&1 & V=$!
"$SDK/.venv/bin/python" "$SDK/tools/preview_ui.py" "$HERE" > "$O/preview.txt" 2>&1 & P=$!
BAD=0
wait $S || BAD=1; grep -E "^(FAIL|WARN|Result)" "$O/sim.txt"
wait $V || BAD=1; grep -vE "^OK" "$O/validate.txt"
wait $P || BAD=1; tail -1 "$O/preview.txt"
wait $T || BAD=1; if [ "$1" = -v ]; then cat "$O/test.txt"; else grep -E "FAIL|slowest|cut while|first picture|alike|GOOD|FAILED" "$O/test.txt"; fi
exit $BAD

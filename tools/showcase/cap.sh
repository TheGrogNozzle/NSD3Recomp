#!/bin/bash
# cap.sh <label> <seconds> <frames> [VAR=value...]: one run of the showcase build. The listed
# frames (comma-separated numbers, e.g. "$(seq -s, 2000 2 3000)") are saved to
# out/showcase/raw/<label>/f-N.png, the log with timestamps to raw/<label>/log.txt; the game
# is closed after <seconds>. The hero takes no damage (no red flashes when monsters
# hit); NO_DAMAGE=0 lets them hurt. The game runs in a window; WINDOWED=0 runs it full
# screen. Only one game ever runs: any earlier one is killed first.
source "$(dirname "$0")/common.sh"
L=$1; S=$2; F=$3; shift 3
mkdir -p "$SHOW_OUT/raw/$L" "$SHOW_OUT/run" "$SHOW_SHADERS"
cd "$SHOW_OUT/run"
pkill -9 -f "$GAME"
env D3_WINDOWED=${WINDOWED:-1} D3_HERO_NO_DAMAGE=${NO_DAMAGE:-1} D3_SCREENSHOT_FRAME=$F D3_SNO_DIR="$SHOW_SNO" D3_CHALLENGE_DIR="$SHOW_CHALLENGE" D3_SCREENSHOT="$SHOW_OUT/raw/$L/f.png" \
    D3_SHADER_CACHE="$SHOW_SHADERS" D3_SAVE_DIR="$SHOW_SAVE" "$@" "$R/tools/showcase/runwrap.sh" $S "$GAME" 2>&1 \
  | perl -MTime::HiRes=time -ne 'BEGIN{$t0=time} printf "%7.2f %s", time-$t0, $_' > "$SHOW_OUT/raw/$L/log.txt"
pkill -9 -f "$GAME"
echo "$L saved $(grep -c "saved to" "$SHOW_OUT/raw/$L/log.txt")"

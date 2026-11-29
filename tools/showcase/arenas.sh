#!/bin/bash
# arenas.sh <worlds...>: a 15-second orbit of each world (an arena), one clip each.
# DIST (negative: times the world's width; default -0.75) and DOWN (degrees, default 50).
source "$(dirname "$0")/common.sh"
F=$(seq -s, 2400 2 3300)
for W in "$@"; do
  "$(dirname "$0")/cap.sh" arena_$W 64 $F D3_LOAD_WORLD=$W D3_CLASS=monk D3_FREECAM_CENTER=${DIST:--0.75},${DOWN:-50},0,12 \
    D3_PHOTO_DIR="$SHOW_OUT/photos" D3_INPUT_SCRIPT="38:F9 38.5:X"
  grep 'dev: free camera on the' "$SHOW_OUT/raw/arena_$W/log.txt"
  "$(dirname "$0")/encode.sh" arena_$W
done

#!/bin/bash
# arenas.sh <worlds...>: a 15-second orbit of each world (an arena), one clip each.
# DIST (negative: times the width of the floor the hero can walk on; default -0.9), DOWN
# (degrees, default 50). NOFOG=1 (the default) draws without the worlds' fog, which hides
# most arenas from up here; BRIGHT=1 (the default) lights the whole arena (D3_FULLBRIGHT),
# as most are dark away from their torches. Set either to 0 for the game's own look.
source "$(dirname "$0")/common.sh"
F=$(seq -s, 2400 2 3300)
EXTRA=()
[ "${NOFOG:-1}" != 0 ] && EXTRA+=(D3_FREECAM_NOFOG=1)
[ "${BRIGHT:-1}" != 0 ] && EXTRA+=(D3_FULLBRIGHT=1)
for W in "$@"; do
  "$(dirname "$0")/cap.sh" arena_$W 64 $F D3_LOAD_WORLD=$W D3_CLASS=monk D3_FREECAM_CENTER=${DIST:--0.9},${DOWN:-50},0,12 \
    "${EXTRA[@]}" D3_PHOTO_DIR="$SHOW_OUT/photos" D3_INPUT_SCRIPT="38:F9 38.5:X"
  grep 'dev: free camera on the' "$SHOW_OUT/raw/arena_$W/log.txt"
  "$(dirname "$0")/encode.sh" arena_$W
done

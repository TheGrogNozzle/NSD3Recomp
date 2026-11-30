#!/bin/bash
# scenes.sh <label>:<scene SNO> ...: a 15-second orbit of a scene no world uses, put in place
# of the flat test world's own (D3_SCENE_SWAP, dev.cpp), one clip each (clips/scene_<label>.mp4).
# Scenes the game's file list leaves out need their files from a loose-files folder
# (D3_SNO_DIR, see tools/showcase/README.md). DIST (negative: times the walkable floor's width;
# default -0.9), DOWN (degrees, default 50); the whole scene is lit (D3_FULLBRIGHT) and drawn
# without fog. AT=<x>,<y> circles that spot instead of the walkable floor's middle, which
# misses some swapped scenes (the hero stands at the world's origin there, so D3_FREECAM_AT's
# offset from the hero is the spot itself).
#   D3_SNO_DIR=... scenes.sh start_screen:33198 qa_knockback:194592
source "$(dirname "$0")/common.sh"
: > "$SHOW_SAVE/cheats/commands.txt"
for A in "$@"; do
  L=${A%%:*}; SNO=${A##*:}
  "$(dirname "$0")/cap.sh" scene_$L 64 $(seq -s, 2000 2 2900) "D3_LOAD_WORLD=Axe FlatWorld" D3_CLASS=monk \
    D3_SCENE_SWAP="*:$SNO" D3_FREECAM_CENTER=${DIST:--0.9},${DOWN:-50},0,12 D3_FREECAM_NOFOG=1 D3_FULLBRIGHT=1 \
    ${AT:+D3_FREECAM_AT=$AT} ${D3_SNO_DIR:+D3_SNO_DIR=$D3_SNO_DIR} D3_INPUT_SCRIPT="| 20:F9 20.5:X"
  grep -E "dev: (scene [0-9]+:|free camera on the)" "$SHOW_OUT/raw/scene_$L/log.txt" | head -4
  "$(dirname "$0")/encode.sh" scene_$L
done

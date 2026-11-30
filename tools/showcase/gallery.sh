#!/bin/bash
# gallery.sh <actor>[:<distance>[:<height>]] ...: a 12-second orbit of each actor on its own,
# spawned calm (it leaves the hero alone) in the flat test world "Axe FlatWorld", one clip
# each (clips/gallery_<actor>.mp4). The game is paused a moment after the spawn so the actor
# holds still; the camera circles the spot it was put down (D3_FREECAM_AT=spawn). <distance>
# (default 30) is how far the camera stands, <height> (default 4) how high above the actor's
# feet it looks. RARITY (default normal) and WORLD change what is spawned and where; actors
# from a loose-files folder need D3_SNO_DIR set; PAUSE (seconds after the hero arrives, default
# 0.9) waits out a long spawn effect (see tools/showcase/README.md).
#   gallery.sh Template_Filler Jill_TEST_mkrig:24 DebugPlainDog:20
source "$(dirname "$0")/common.sh"
mkdir -p "$SHOW_SAVE/cheats"
for A in "$@"; do
  IFS=: read -r NAME DIST HEIGHT <<< "$A"
  P=${PAUSE:-0.9}
  echo "spawn $NAME ${RARITY:-normal} 0 25 calm" > "$SHOW_SAVE/cheats/commands.txt"
  "$(dirname "$0")/cap.sh" gallery_$NAME 50 $(seq -s, 700 2 1400) "D3_LOAD_WORLD=${WORLD:-Axe FlatWorld}" D3_CLASS=monk \
    D3_FREECAM_AT=spawn,${HEIGHT:-4} D3_FREECAM_CENTER=${DIST:-30},28,200,30 D3_FREECAM_NOFOG=1 D3_FULLBRIGHT=1 \
    ${D3_SNO_DIR:+D3_SNO_DIR=$D3_SNO_DIR} D3_INPUT_SCRIPT="| $P:F9 $(echo "$P + 0.1" | bc):PLUS $(echo "$P + 0.3" | bc):X"
  grep -E "cheats: (spawned|no actor|the game would not)" "$SHOW_OUT/raw/gallery_$NAME/log.txt"
  "$(dirname "$0")/encode.sh" gallery_$NAME
done
: > "$SHOW_SAVE/cheats/commands.txt"

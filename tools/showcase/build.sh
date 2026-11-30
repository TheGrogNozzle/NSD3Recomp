#!/bin/bash
# build.sh: configures and builds the 2560x1440 showcase build (cheats, developer tools, loose
# files for the 1.0 arenas, Season 22, live theme switching, offline Challenge Rifts, the
# graphics options, no achievement pop-ups, PvP matches, and the Anniversary, cow level and
# secret areas events) in build/showcase-2k.
source "$(dirname "$0")/common.sh"
cmake -S "$R" -B "$SHOW_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DD3_MOD_CHEATS=1 -DD3_MOD_DEV_TOOLS=1 -DD3_MOD_LOOSE_FILES=1 -DD3_MOD_RENDER_SIZE=2560x1440 \
  -DD3_MOD_SEASON=22 -DD3_MOD_THEME=Pick -DD3_MOD_CHALLENGE=rotate \
  -DD3_MOD_GRAPHICS=Anisotropic,TextureDetail,Sharpen,Shadows -DD3_MOD_QOL=NoAchievementPopups,NoAutosaveNotice \
  -DD3_MOD_PVP=1 -DD3_MOD_EVENTS=Anniversary,CowLevel,SecretAreas -DD3_MOD_FILTERS=1 -DD3_MOD_CHASE_CAMERA=1 \
  -DD3_SAVE_DIR="$SHOW_SAVE" "$@" && ninja -C "$SHOW_BUILD"

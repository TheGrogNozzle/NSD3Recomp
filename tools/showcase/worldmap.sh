#!/bin/bash
# worldmap.sh <label> <world> [orbit|map|both]: <world> is the SNO name (trOUT_Town), not
# the number; an unknown name leaves the game at the menus.
# Loads a whole world at once (the
# KEEP_ALL_SCENES_ACTIVE rule) and captures
#   orbit: a free-camera orbit over all of it, clips/<label>_orbit.mp4 (brightened);
#   map:   a flat top-down map of every scene (D3_MAP_SIZE=world), maps/<label>.png at up to
#          16384 px, and maps/<label>_4k.png, brightened.
# DIST (negative: times the world's width; default -0.85), DOWN (degrees, default 38) and
# ORBIT (degrees a second, default 4) shape the orbit; WAIT (seconds after the hero is in the
# game, default 20) lets every scene stream in before the free camera goes on.
# GAMMA (default 1.5) brightens the 4K map; 1 for worlds that are bright already.
# The rule is set back afterwards.
source "$(dirname "$0")/common.sh"
L=$1; W=$2; WHAT=${3:-both}
H="$R/tools/showcase"
T=${WAIT:-20}
# D3_LOAD_WORLD skips the menus. Times after the "|" count from the hero being in the game.
MENU=""
RULES="$SHOW_SAVE/cheats/rules.txt"
mkdir -p "$SHOW_SAVE/cheats" "$SHOW_OUT/maps"
OLD_RULES="$(cat "$RULES" 2>/dev/null)"
echo "KEEP_ALL_SCENES_ACTIVE on" > "$RULES"
trap 'printf "%s" "$OLD_RULES" > "$RULES"' EXIT

# The map first: its log also times the orbit run.
if [ "$WHAT" != orbit ]; then
  D="$SHOW_OUT/raw/${L}_map"
  "$H/cap.sh" ${L}_map $(( T + 420 )) $(seq -s, 300 300 30000) D3_LOAD_WORLD=$W \
    D3_FREECAM_CENTER=300,89.5,90,0 D3_MAP_SIZE=world D3_MAP_HEIGHT=${MAP_HEIGHT:-500} \
    D3_PHOTO_MAX=16384 D3_PHOTO_DIR="$D" D3_INPUT_SCRIPT="$MENU | $T:F9 $(( T + 1 )):MINUS"
  grep -h 'dev: map\|dev: free camera on the' "$D/log.txt"
  P=$(ls -t "$D"/Map*.png 2>/dev/null | grep -v tile | head -1)
  [ -n "$P" ] || { echo "no map for $L"; exit 1; }
  cp "$P" "$SHOW_OUT/maps/$L.png"
  # ffmpeg can't read 16k PNGs; sips shrinks first.
  sips -Z 4096 "$P" --out "$D/small.png" >/dev/null
  ffmpeg -y -loglevel error -i "$D/small.png" -vf "eq=gamma=${GAMMA:-1.5}:saturation=1.15" "$SHOW_OUT/maps/${L}_4k.png"
  echo "$L map: $(sips -g pixelWidth -g pixelHeight "$P" | tail -2 | tr -s ' \n' ' ')"
  # The frames saved every 300 were only for timing; the log keeps their times.
  python3 -c 'import glob,os,sys; [os.remove(f) for f in glob.glob(os.path.join(sys.argv[1], "f-*.png"))]' "$D"
fi

if [ "$WHAT" != map ]; then
  # Frames count from launch and loading times vary, so the map run's log (frames saved every
  # 300) tells which frame the free camera came on at; the orbit run is timed the same way.
  # The game runs at about 25 fps with everything loaded; 900 frames is 36 s of orbit.
  F0=$(perl -ne '$on=$1 if /^ *([\d.]+) dev: free camera on/; push @f,[$1,$2] if /^ *([\d.]+) metal: frame (\d+) saved/;
      END{ for(@f){ if($on && $$_[0]>$on+3){print $$_[1]; exit} } print 4000 }' "$SHOW_OUT/raw/${L}_map/log.txt" 2>/dev/null)
  "$H/cap.sh" ${L}_orbit $(( T + 240 )) $(seq -s, $F0 1 $(( F0 + 900 ))) D3_LOAD_WORLD=$W \
    D3_FREECAM_CENTER=${DIST:--0.85},${DOWN:-38},30,${ORBIT:-4} D3_FREECAM_NOFOG=1 \
    D3_INPUT_SCRIPT="$MENU | $T:F9 $T.5:X"
  grep -h 'dev: free camera on the' "$SHOW_OUT/raw/${L}_orbit/log.txt"
  VF="eq=gamma=1.7:saturation=1.2" "$H/encode.sh" ${L}_orbit
fi

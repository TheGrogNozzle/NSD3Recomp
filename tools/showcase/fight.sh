#!/bin/bash
# fight.sh <label> <monster A> <monster B> <world>: two monsters set on each other (the cheats'
# "fight" command: teams 15 and 16, which are friendly to players, so the hero takes no damage),
# filmed by a free camera that follows the midpoint of the fight, to clips/<label>.mp4.
#   fight.sh diablo_vs_butcher Pandemonium_Diablo Butcher PvP_Zolt_Arena
# HP=a,b starts each at that fraction of its life (default 1,0.3: that pair ends in about 85 s);
# SECS (default 100) is how long after launch to film; DIST and DOWN place the camera.
# Every second frame is saved: the game renders about 57 fps, the saver keeps up with half that.
# What works: the story Diablo stays invulnerable and the story Butcher hangs on his hook
# without their encounter scripts, x1_LR_Boss_Butcher stays untargetable, Uber_TerrorDiablo
# never attacks; Pandemonium_Diablo, p43_d1_Boss_Diablo and TerrorDiablo against Butcher or
# P76_LR_Boss_Butcher fight both ways. Diablo's model doesn't draw in PVP_Butcher_Arena_01.
source "$(dirname "$0")/common.sh"
L=$1; A=$2; B=$3; W=$4; SECS=${SECS:-100}
LAST=$(( 600 + (SECS - 14) * 57 ))
mkdir -p "$SHOW_SAVE/cheats"
echo "fight $A $B 30" > "$SHOW_SAVE/cheats/commands.txt"
"$(dirname "$0")/cap.sh" $L $(( SECS + 70 )) $(seq -s, 600 2 $LAST) D3_LOAD_WORLD=$W D3_CLASS=monk \
  D3_FIGHT_HP=${HP:-1,0.3} D3_FREECAM_CENTER=${DIST:-95},${DOWN:-58},0,5 D3_FREECAM_FOLLOW=fight \
  D3_FREECAM_NOFOG=1 D3_INPUT_SCRIPT="| 3:F9 3.5:X"
grep 'cheats: fight hp' "$SHOW_OUT/raw/$L/log.txt" | grep -m1 dead
# Frame 2n is n/28.4 s of game time; encode at that rate so the clip plays in real time.
VF="fps=30,eq=gamma=1.15:saturation=1.1" "$(dirname "$0")/encode.sh" $L 28.4

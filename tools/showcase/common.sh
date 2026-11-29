# Sourced by the showcase scripts. Everything they make or read stays inside the repo, in
# folders git ignores: the build in build/, game data in game/, the save in save/, the
# shader cache in cache/ and captures in out/. Override any of these in the environment.
R="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
: "${SHOW_BUILD:=$R/build/showcase-2k}"          # build.sh configures it
: "${SHOW_SNO:=$R/game/showcase/loose26}"       # loose SNO files (the 1.0 arenas from tools/port10), D3_SNO_DIR
: "${SHOW_CHALLENGE:=$R/game/showcase/rift_data}"  # saved challengerift_*.dat files, D3_CHALLENGE_DIR
: "${SHOW_SAVE:=$R/save/showcase}"              # a save of its own, with cheats/ and theme/
: "${SHOW_SHADERS:=$R/cache/showcase}"
: "${SHOW_OUT:=$R/out/showcase}"                # raw/ frames, clips/, stills/, sheet/, maps/
GAME="$SHOW_BUILD/d3"

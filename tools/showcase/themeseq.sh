#!/bin/bash
# themeseq.sh <start delay> <gap> <requests...>: writes each season-theme request (14-37, off,
# default) to the save's theme/request.txt in turn, for a game started at the same time.
source "$(dirname "$0")/common.sh"
d=$1; g=$2; shift 2
sleep $d
for r in "$@"; do echo "$r" > "$SHOW_SAVE/theme/request.txt"; sleep $g; done

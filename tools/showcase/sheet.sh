#!/bin/bash
# sheet.sh <label> [count=16]: a 4-column contact sheet of raw/<label>, evenly spaced, to sheet/<label>.jpg.
source "$(dirname "$0")/common.sh"
L=$1; N=${2:-16}
T="$SHOW_OUT/sheet/tmp"; rm -rf "$T"; mkdir -p "$T"
cd "$SHOW_OUT/raw/$L" || exit 1
files=($(ls f-*.png | sort -t- -k2 -n)); tot=${#files[@]}
for ((i=0;i<N;i++)); do f=${files[$((i*tot/N))]}; cp $f "$T/s$(printf %02d $i).png"; echo -n "${f#f-} "; done; echo
ffmpeg -y -loglevel error -i "$T/s%02d.png" -vf "scale=640:-1,tile=4x$(( (N+3)/4 ))" -frames:v 1 "$SHOW_OUT/sheet/$L.jpg"

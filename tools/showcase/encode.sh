#!/bin/bash
# encode.sh <label> [fps=30]: raw/<label>/f-*.png -> clips/<label>.mp4 (H.264, crf 17). VF="..." adds a filter,
# e.g. VF="eq=gamma=1.7:saturation=1.2" for the dark whole-world views. Frames are kept.
source "$(dirname "$0")/common.sh"
L=$1; FPS=${2:-30}
mkdir -p "$SHOW_OUT/clips"; cd "$SHOW_OUT/raw/$L" || exit 1
ls f-*.png | sort -t- -k2 -n | sed "s/^/file '/; s/$/'/" > frames.txt
ffmpeg -y -loglevel error -r $FPS -f concat -safe 0 -i frames.txt ${VF:+-vf "$VF"} -c:v libx264 -preset slow -crf 17 \
  -pix_fmt yuv420p -movflags +faststart "$SHOW_OUT/clips/$L.mp4" && echo "$L.mp4 $(du -h "$SHOW_OUT/clips/$L.mp4" | cut -f1)"

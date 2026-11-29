#!/bin/bash
# still.sh <label> <name> <fraction>: copies the frame that far through raw/<label> to stills/<name>.png.
source "$(dirname "$0")/common.sh"
mkdir -p "$SHOW_OUT/stills"; cd "$SHOW_OUT/raw/$1" || exit 1
files=($(ls f-*.png | sort -t- -k2 -n)); n=${#files[@]}
i=$(python3 -c "print(min($n-1,int($3*$n)))"); cp ${files[$i]} "$SHOW_OUT/stills/$2.png" && echo "$2 <- ${files[$i]}"

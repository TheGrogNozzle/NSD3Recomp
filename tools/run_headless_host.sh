#!/bin/sh
# Start the headless LAN host (a build configured with -DD3_HEADLESS_HOST=ON) and keep its log.
# Usage: tools/run_headless_host.sh <build>/d3 <save folder> [player name]
# The save folder holds the host's hero; use a copy, not the one you play with.
# Ctrl-C (or kill) stops it.
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
if [ $# -lt 2 ]; then
    echo "usage: $0 <d3 built with D3_HEADLESS_HOST=ON> <save folder> [player name]" >&2
    exit 2
fi
binary=$1
save=$2
name=${3:-Server}
[ -x "$binary" ] || { echo "$binary is not a program" >&2; exit 2; }
[ -d "$save" ] || { echo "$save is not a folder" >&2; exit 2; }
save=$(cd "$save" && pwd)
log="$save/server.log"

ip=""
if command -v ipconfig >/dev/null 2>&1; then
    ip=$(ipconfig getifaddr en0 2>/dev/null || ipconfig getifaddr en1 2>/dev/null || true)
elif command -v hostname >/dev/null 2>&1; then
    ip=$(hostname -I 2>/dev/null | cut -d' ' -f1 || true)
fi
echo "Headless host '$name' starting; log: $log"
echo "Players join with Local Communication (pause menu > View Players Nearby)."
[ -n "$ip" ] && echo "If it is not listed, start the player's game with D3_LDN_PEERS=$ip"

cd "$save"
D3_SAVE_DIR="$save" D3_PLAYER_NAME="$name" exec "$binary" >"$log" 2>&1

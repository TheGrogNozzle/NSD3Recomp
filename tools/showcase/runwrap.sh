#!/bin/bash
# runwrap.sh <seconds> <command...>: runs the command, then force-closes it and any showcase game.
source "$(dirname "$0")/common.sh"
secs=$1; shift
"$@" &
pid=$!
( sleep $secs; kill -9 $pid 2>/dev/null; pkill -9 -f "$GAME" ) &
wd=$!
wait $pid
pkill -9 -f "$GAME"
kill $wd 2>/dev/null
exit 0

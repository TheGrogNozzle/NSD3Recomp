#!/bin/sh
# Run from this folder (./diablo3.sh) to set up the game from your own files, and to play it.
cd "$(dirname "$0")" || exit 1
if [ -x .venv/bin/python3 ]; then exec .venv/bin/python3 tools/installer.py "$@"; fi
exec python3 tools/installer.py "$@"

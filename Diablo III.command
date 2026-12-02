#!/bin/bash
# Double-click in Finder to set up the game from your own files, and to play it.
cd "$(dirname "$0")" || exit 1
if [ -x .venv/bin/python3 ]; then exec .venv/bin/python3 tools/installer.py "$@"; fi
if ! xcode-select -p >/dev/null 2>&1; then
    echo "Apple's command line tools are needed first (they include Python and git)."
    echo "An installer opens now: accept it, then double-click Diablo III.command again."
    xcode-select --install
    exit 1
fi
exec python3 tools/installer.py "$@"

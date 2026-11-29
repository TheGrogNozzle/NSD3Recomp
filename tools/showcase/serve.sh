#!/bin/bash
# Serve ~/Pictures/Diablo III/Showcase to phones on the same Wi-Fi: tools/showcase/serve.sh [--port N]
# Prints the LAN URL to open on the phone. See serve.py for the options.
exec python3 "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/serve.py" "$@"

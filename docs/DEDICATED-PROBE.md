# Dedicated simulation probe (issue #17)

This is an opt-in development probe, **not Online play**. It starts a
PS4-backed 2.7.7 simulation from the initial campaign world with no local
hero, controller, graphics window, audio device, room or listener. It exits
after the world finishes loading and 120 server-clock ticks pass without a
player. It does not log in, run a relay, join a game or implement replication.

Use a separate build alongside your normal game. Prepare your own read-only
runtime and marked pack with the [PS4-only guide](PS4-ONLY.md), and use a
compatible bootstrapped Decomp checkout.

```sh
cmake -S . -B build/dedicated-probe -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DD3_DEDICATED_PROBE=ON -DD3_NO_SWITCH=ON -DD3_SIZE_HINTS= \
  -DD3_MOD_LOOSE_FILES=1 -DD3_DECOMP_DIR="$DECOMP" \
  -DD3_GAME_DIR="$GAME" -DD3_SNO_DIR="$PACK"
cmake --build build/dedicated-probe --target d3
python3 tools/run_dedicated_probe.py build/dedicated-probe/d3
```

The launcher is macOS-only for this milestone. It starts the probe with a
network-denying sandbox, absolute paths and a fresh private save directory. It
does not fall back to launching unsandboxed. It prints the log path and checks
both the exit code and the engine's checkpoints. Builds without
`D3_DEDICATED_PROBE` retain their existing startup, graphics and Local
Communication behavior.

## Game-independent checks

```sh
python3 -m unittest discover -s tools -p test_run_dedicated_probe.py -v
T=$(mktemp -d)
c++ -std=c++17 -I src -fsanitize=address,undefined \
  tools/test_dedicated_probe.cpp src/host/dedicated_probe.cpp -o "$T/test"
mkdir "$T/saves"
for case in pass player failed-world; do D3_SAVE_DIR="$T/saves" "$T/test" "$case"; done
touch "$T/saves/existing"
D3_SAVE_DIR="$T/saves" "$T/test" bad-save
```

## Validation

The macOS arm64 PS4-backed build passed through the launcher with its null
renderer, dummy audio driver, network denied and a fresh save. The engine
reported both checkpoints in order and the child exited 0:

```text
dedicated probe: starting world created
dedicated probe: starting world + 120 simulation ticks with zero players
```

No hero or account save was created. The separate normal build was also
configured and the settings and CGame objects compiled with the probe off;
its LAN default remained on. Normal gameplay and LAN were not rerun for
this change. The tests below cover marker ordering, failing exits,
unexpected players, world failure and rejection of an existing save.

## Why not just use the existing server mode?

The console's hidden server initializes simulation and skips client-game
initialization. It also skips the normal initial-world request,
`SNetworkStart()`, and outbound replication. The probe adds only the
initial-world request and instrumentation to that role. Neither
`D3_HEADLESS=1` nor `GAME_PARTS_HIDDEN_SERVER` alone is a dedicated
multiplayer server; the former hides the window and the latter does not
send gameplay state. The original `GameStartServer()` is a separate
Battle.net path; this probe does not use it.

Next milestone: a distinct server-only networked role with explicit
world/configuration and worker identity. Bring up synthetic room admission and
replication to two guests over loopback, with no phantom host hero or player
slot, and prove one guest can leave while the other keeps playing. Do not
expose LAN packets or port-forward the LAN host. No passcode UI or public
room service is added by this probe.

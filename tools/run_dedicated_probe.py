#!/usr/bin/env python3
"""Run the macOS dedicated simulation probe once, with a fresh private save and no network."""
# SPDX-License-Identifier: GPL-3.0-or-later

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

STARTED = "dedicated probe: starting world created"
PASSED = "dedicated probe: starting world + 120 simulation ticks with zero players"
SANDBOX = Path("/usr/bin/sandbox-exec")
PROFILE = "(version 1) (allow default) (deny network*)"


def passes(returncode, output):
    lines = output.splitlines()
    return returncode == 0 and STARTED in lines and PASSED in lines and lines.index(STARTED) < lines.index(PASSED)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path, help="d3 built with D3_DEDICATED_PROBE=ON")
    parser.add_argument("--game", type=Path, help="override the PS4 runtime root")
    parser.add_argument("--pack", type=Path, help="override the marked PS4 no-Switch pack")
    args = parser.parse_args()

    if sys.platform != "darwin" or not SANDBOX.is_file():
        parser.error("this runner requires macOS sandbox-exec; it never falls back to an unisolated run")
    binary = args.binary.resolve()
    if not binary.is_file() or not os.access(binary, os.X_OK):
        parser.error("binary does not exist or is not executable")
    run = Path(tempfile.mkdtemp(prefix="d3-dedicated-probe-")).resolve()
    save = run / "save"
    save.mkdir()
    log = run / "probe.log"
    env = {k: v for k, v in os.environ.items() if not k.startswith(("D3_", "SDL_"))}
    env["D3_SAVE_DIR"] = str(save)
    if args.game:
        env["D3_GAME_DIR"] = str(args.game.resolve())
    if args.pack:
        env["D3_SNO_DIR"] = str(args.pack.resolve())
    try:
        with log.open("wb") as out:
            result = subprocess.run(
                [str(SANDBOX), "-p", PROFILE, str(binary), "--dedicated-probe"],
                stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT,
                cwd=run, env=env, timeout=110, check=False,
            )
    except (OSError, subprocess.TimeoutExpired) as exc:
        print(f"Dedicated probe could not complete: {exc}\nLog: {log}", file=sys.stderr)
        return 1
    output = log.read_text(errors="replace")
    if not passes(result.returncode, output):
        print(f"Dedicated probe failed (exit {result.returncode}). Log: {log}", file=sys.stderr)
        print("\n".join(output.splitlines()[-12:]), file=sys.stderr)
        return 1
    print(f"PASS: initial world and 120 server ticks, no players. Log: {log}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

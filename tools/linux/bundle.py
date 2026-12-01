#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Gather a Linux build into one folder that can be copied to another machine, such as a
Steam Deck (docs/LINUX.md).

The folder holds the program, a start script (diablo3.sh) that points the game at the
folders beside it, and, when asked, copies of the player's own game files:

    d3                  the program
    diablo3.sh          start this (or add it to Steam as a non-Steam game)
    game/               --game: the game folder (D3_GAME_DIR)
    pack/               --pack: the converted PS4 files (D3_SNO_DIR)
    ps4shaders/         --ps4-shaders: the translated PS4 shaders (D3_PS4_SHADERS)
    shaders/            --shader-cache: translated Switch shaders (D3_SHADER_CACHE)
    save/               made on the first start (D3_SAVE_DIR)

Game files are only ever copied from folders on this machine into the folder named by
--out, which must be outside the repository.

    python3 tools/linux/bundle.py --build build/linux --out /path/to/d3-linux \\
        --game /path/to/ps4only/game --pack /path/to/pack --ps4-shaders /path/to/ps4shaders
"""
import argparse
import os
import pathlib
import shutil
import stat
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]

SCRIPT = """#!/bin/sh
# Starts Diablo III with the folders beside this script (tools/linux/bundle.py in
# NSD3Recomp). Any D3_ setting already in the environment wins, so Steam's launch options
# can still change them: D3_CONTROLLER_SCHEME=playstation %command%
here="$(cd "$(dirname "$0")" && pwd)"
use() {  # use NAME FOLDER: set NAME to FOLDER when NAME is unset and FOLDER exists
    eval "given=\\${$1+x}"
    if [ -z "$given" ] && [ -d "$2" ]; then export "$1=$2"; fi
}
use D3_GAME_DIR "$here/game"
use D3_SNO_DIR "$here/pack"
use D3_PS4_SHADERS "$here/ps4shaders"
mkdir -p "$here/save" "$here/shaders"
use D3_SAVE_DIR "$here/save"
use D3_SHADER_CACHE "$here/shaders"
cd "$here" || exit 1
# Started from Steam there is no terminal: keep what the game prints in save/log.txt.
if [ -t 2 ]; then exec "$here/d3" "$@"; fi
exec "$here/d3" "$@" 2>>"$here/save/log.txt"
"""


def copy_folder(source, target, what):
    source = pathlib.Path(source).resolve()
    if not source.is_dir():
        sys.exit(f"bundle: {what}: no folder {source}")
    if target.exists():
        print(f"bundle: {what}: {target} is there already; left as it is (delete it to copy again)")
        return
    print(f"bundle: copying {what} from {source} ...")
    shutil.copytree(source, target, symlinks=False)


def glibc_needed(program):
    """The newest glibc version the program asks for, from its version references."""
    try:
        out = subprocess.run(["objdump", "-T", str(program)], capture_output=True, text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError):
        return None
    versions = set()
    for word in out.split():
        word = word.strip("()")
        if word.startswith("GLIBC_") and word[6:7].isdigit():
            versions.add(tuple(int(p) for p in word[6:].split(".") if p.isdigit()))
    return ".".join(map(str, max(versions))) if versions else None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", default=str(ROOT / "build" / "linux"), help="the build folder (default build/linux)")
    parser.add_argument("--out", required=True, help="the folder to make (outside the repository)")
    parser.add_argument("--game", help="copy this game folder in as game/")
    parser.add_argument("--pack", help="copy this converted-PS4-files folder in as pack/")
    parser.add_argument("--ps4-shaders", help="copy this translated-PS4-shaders folder in as ps4shaders/")
    parser.add_argument("--shader-cache", help="copy this translated-Switch-shaders folder in as shaders/")
    args = parser.parse_args()

    program = pathlib.Path(args.build) / "d3"
    if not program.is_file():
        sys.exit(f"bundle: no program at {program}; build first (cmake --build {args.build})")
    out = pathlib.Path(args.out).resolve()
    if out == ROOT or ROOT in out.parents:
        sys.exit("bundle: --out must be outside the repository: the folder can hold game files, which never go into git")
    out.mkdir(parents=True, exist_ok=True)

    shutil.copy2(program, out / "d3")
    script = out / "diablo3.sh"
    script.write_text(SCRIPT)
    for path in (out / "d3", script):
        path.chmod(path.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)

    for value, name, what in ((args.game, "game", "game files"), (args.pack, "pack", "converted PS4 files"),
                              (args.ps4_shaders, "ps4shaders", "PS4 shaders"),
                              (args.shader_cache, "shaders", "Switch shaders")):
        if value:
            copy_folder(value, out / name, what)

    glibc = glibc_needed(out / "d3")
    print(f"bundle: {out} is ready; start {script}")
    if glibc:
        print(f"bundle: the program needs glibc {glibc} or newer (SDL2 and a Vulkan driver come from the system)")


if __name__ == "__main__":
    main()

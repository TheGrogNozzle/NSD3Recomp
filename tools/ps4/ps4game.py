#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""ps4game.py: a game folder (for D3_GAME_DIR) holding the PS4 release's archives, so the game
runs from the PS4's data with no Switch romfs.

    python3 tools/ps4/ps4game.py --ps4 /path/to/PS4 --out /path/to/ps4game

OUT/romfs/CPKs holds the base game's archives, each replaced by the update's copy where it has
one, and OUT/romfs/Update/CPKs the update's patches, which the game applies in order
(SNOFilesApplyAllHotfixInFolder). They are symbolic links: nothing is copied. Nothing is
decrypted or unpacked; only the archives (CPKs) are used, never the PS4's executable.

The PS4's files that differ from what the game reads (textures, models, shaders and the rest)
come from the PS4 pack (tools/ps4/ps4pack.py) in the Loose Files folder (D3_SNO_DIR), which the
game reads before the archives; the rest have only an older header version, which the Loose
Files mod rewrites as the game reads it (D3_MOD_LOOSE_FILES).
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ps4pack import game_folders  # noqa: E402


def link_folder(sources, dst):
    """Link every .cpk of the folders in `sources` into dst, a later folder's copy winning.
    Returns the names linked."""
    os.makedirs(dst, exist_ok=True)
    chosen = {}
    for folder in sources:
        if os.path.isdir(folder):
            for name in sorted(os.listdir(folder)):
                if name.lower().endswith('.cpk'):
                    chosen[name] = os.path.join(folder, name)
    for name in sorted(os.listdir(dst)):
        path = os.path.join(dst, name)
        if os.path.islink(path) and name not in chosen:
            os.remove(path)
    for name, src in chosen.items():
        path = os.path.join(dst, name)
        if os.path.islink(path):
            if os.readlink(path) == src:
                continue
            os.remove(path)
        elif os.path.exists(path):
            sys.exit('%s exists and is not a link; not touching it' % path)
        os.symlink(src, path)
    return sorted(chosen)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--ps4', action='append', default=[], required=True,
                    help='your PS4 copy (as for ps4pack.py): the base game and the update')
    ap.add_argument('--out', required=True, help='the game folder to make (set D3_GAME_DIR to it)')
    a = ap.parse_args()
    folders = game_folders(a.ps4)
    if not folders:
        ap.error('--ps4 must name a folder holding CPKs/, or one holding such folders (base game and update)')
    romfs = os.path.join(os.path.abspath(a.out), 'romfs')
    cpks = link_folder([os.path.join(f, 'CPKs') for f in folders], os.path.join(romfs, 'CPKs'))
    patches = link_folder([os.path.join(f, 'Update', 'CPKs') for f in folders], os.path.join(romfs, 'Update', 'CPKs'))
    print('%s: %d archives, %d patches (from %s)' % (romfs, len(cpks), len(patches), ', '.join(folders)))


if __name__ == '__main__':
    main()

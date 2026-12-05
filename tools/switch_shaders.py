#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Every Switch shader program in the player's copy, written to the shader cache to translate.

    python3 tools/switch_shaders.py --romfs <Switch copy>/romfs --cache <shader cache>

The game's shaders are in its shader files (Shaders/*.shd in the RomFS's archives): each pass
of a file holds a vertex and a pixel program as GLSLC output (docs/SHADERS.md). The renderers
name a program by the FNV-1a hash of its GPU code, and write <hash>.code (the code up to the
end of its instructions) for one they meet that is not translated yet; this writes the same
file for every program in the copy, so that tools/shader_translate.py --cache translates them
all before the game first starts, instead of only those a run of the game met. It writes only
the .code files that are not there yet.

Nothing of the game leaves the player's computer: the cache is theirs, and git ignores it.
"""
import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, 'ps4'))
sys.path.insert(0, os.path.join(HERE, 'ps4shader'))

GPU_CODE = 0            # GLSLC_SECTION_TYPE_GPU_CODE
SECTION_SIZE = 0x90     # a GLSLC section header
CONTROL_END = 0x6f8     # in the control section: where the instructions end, less 0x30


def programs(shd):
    """{hash: code} for the programs of a .shd file (with its 16-byte header)."""
    import reflect as R
    out = {}
    for _, _, rec in R.stages(shd[16:]):
        g = rec[0x10:]
        for s in range(struct.unpack_from('<I', g, 0x4c)[0]):
            h = SECTION_SIZE + s * SECTION_SIZE
            _, data, kind = struct.unpack_from('<3I', g, h)
            if kind != GPU_CODE:
                continue
            control_at, code_at, code_size, control_size = struct.unpack_from('<4I', g, h + 0x30)
            code = g[data + code_at:data + code_at + code_size]
            control = g[data + control_at:data + control_at + control_size]
            # As the renderers do (nvn_vulkan.cpp, ShaderSetup): the instructions' end, from the
            # control section, else the whole code.
            end = struct.unpack_from('<I', control, CONTROL_END)[0] if control_size >= CONTROL_END + 4 else 0
            length = end + 0x30 if end >= 0x50 and end + 0x30 <= code_size else code_size
            out[R.fnv1a(code)] = code[:length]
    return out


def extract(romfs, cache, log=print):
    """Writes <hash>.code for each program in the copy's shader files not in the cache yet.
    Returns (programs found, files written)."""
    import ps4pack as P
    arc = P.Archives()
    files = P.game_files(arc, [romfs], '', P.ARCHIVES.__contains__)
    names = sorted(k for k in files if k.startswith('shaders\\') and k.endswith('.shd'))
    found = {}
    for name in names:
        found.update(programs(arc.read(*files[name])))
    os.makedirs(cache, exist_ok=True)
    written = 0
    for h, code in found.items():
        path = os.path.join(cache, '%016x.code' % h)
        if not os.path.exists(path):
            with open(path, 'wb') as f:
                f.write(code)
            written += 1
    log(f"Shaders: {len(found)} programs in {len(names)} shader files of your copy; {written} new to translate.")
    return len(found), written


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--romfs', required=True, help="your Switch copy's romfs folder")
    ap.add_argument('--cache', required=True, help='the shader cache (D3_SHADER_CACHE)')
    args = ap.parse_args()
    found, _ = extract(args.romfs, args.cache)
    return 0 if found else 1


if __name__ == '__main__':
    sys.exit(main())

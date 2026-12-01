#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Read the shader reflection both versions of the game ship.

Switch stage records hold a GLSLC output (the layout the game's own NVNShaderReflector reads);
PS4 stage records hold a Gnm program followed by PSSL reflection. Both name the same constants,
so a PS4 shader's constant, texture and vertex-input slots can be matched to the Switch ones.
"""
import struct

GLSLC_GPU_CODE = 0     # GLSLC_SECTION_TYPE_GPU_CODE
GLSLC_REFLECTION = 3  # GLSLC_SECTION_TYPE_REFLECTION


def _cstr(b, o):
    return b[o:b.index(b'\0', o)].decode('latin1')


def stages(shd):
    """Yield (pass, 'vs'|'ps', record) for a .shd body (the 16-byte file header removed)."""
    co, cs = struct.unpack_from('<2I', shd, 0x28)
    blob = shd[co:co + cs]
    if cs < 16:
        return
    n = struct.unpack_from('<i', shd, 0x14)[0]
    for p in range(n):
        for i, name in ((0, 'vs'), (8, 'ps')):
            so, ss = struct.unpack_from('<2I', blob, p * 16 + i)
            if ss:
                yield p, name, blob[n * 16 + so:n * 16 + so + ss]


def switch(rec):
    """GLSLC reflection: {'uniforms': {name: (binding, offset, block)}, 'samplers': {name: unit},
    'inputs': {name: location}, 'blocks': {name: binding}, 'code': the GPU code section}."""
    g = rec[0x10:]
    nsec = struct.unpack_from('<I', g, 0x4c)[0]
    out = {'uniforms': {}, 'samplers': {}, 'inputs': {}, 'blocks': {}, 'code': None}
    for s in range(nsec):
        h = 0x90 + s * 0x90
        size, data, typ = struct.unpack_from('<3I', g, h)
        if typ == GLSLC_GPU_CODE:
            do, ds = struct.unpack_from('<2I', g, h + 0x34)
            out['code'] = g[data + do:data + do + ds]
        if typ != GLSLC_REFLECTION:
            continue
        (nblk, blko, nuni, unio, ninp, inpo) = struct.unpack_from('<6I', g, h + 0x2c)
        spo = struct.unpack_from('<I', g, h + 0x68)[0]
        base = data
        pool = base + spo

        def name(o):
            return _cstr(g, pool + struct.unpack_from('<I', g, o)[0])

        def first(bits, binds):
            for i in range(6):
                if bits >> i & 1:
                    return binds[i]
            return -1
        blocks = []
        for i in range(nblk):
            o = base + blko + i * 0x6c
            bits = struct.unpack_from('<I', g, o + 0x30)[0]
            blocks.append(first(bits, struct.unpack_from('<6i', g, o + 0x34)))
            out['blocks'][name(o)] = blocks[-1]
        for i in range(nuni):
            o = base + unio + i * 0xa4
            typ_, blk, off = struct.unpack_from('<Iii', g, o + 0x28)
            bits = struct.unpack_from('<I', g, o + 0x44)[0]
            binds = struct.unpack_from('<6i', g, o + 0x48)
            in_ubo = g[o + 0x64]
            n = name(o)
            if in_ubo:
                out['uniforms'][n] = (blocks[blk] if 0 <= blk < len(blocks) else -1, off, blk)
            else:
                out['samplers'][n] = first(bits, binds)
        for i in range(ninp):
            o = base + inpo + i * 0x5c
            out['inputs'][name(o)] = struct.unpack_from('<i', g, o + 0x30)[0]
    return out


def fnv1a(data):
    """The hash the Metal renderer names a Switch shader by (nvn_metal.mm FunctionFor)."""
    h = 0xcbf29ce484222325
    for x in data:
        h = ((h ^ x) * 0x100000001b3) & 0xffffffffffffffff
    return h


def ps4(rec):
    """PSSL reflection after the Gnm program in a PS4 stage record.

    Returns {'resources': [(slot, size, kind, name)], 'constants': {name: (offset, size, type)},
    'samplers': [(slot, name)], 'inputs': [(type, semantic, index, resource, name)],
    'outputs': [...], 'gnm': bytes from 'Shdr' to the end of the 'OrbShdr' footer,
    'after': the bytes between the footer and the reflection}. The footer ('OrbShdr', the
    program's length, slots and hash) is 0x1c bytes; the reflection's resource count follows
    it, or a table the program reads first ('after').
    Resource kind 0x6a0416 is a constant buffer; 0x305xx a texture whose low byte is its
    dimension (2 = 2D, 4 = cube).

    The reflection's first word counts a table between the resources and the constants
    (32 bytes each: offset, constant index, type, ..., name), of the constants the program
    reads; most programs have none. 'elements_at' is where the constants start, from the
    reflection's start."""
    shdr = rec.find(b'Shdr')
    while shdr >= 3 and rec[shdr - 3:shdr] == b'Orb':
        shdr = rec.find(b'Shdr', shdr + 1)
    k = rec.find(b'OrbShdr')
    try:
        return _ps4_reflection(rec, shdr, k, k + 0x20)
    except (ValueError, struct.error, IndexError):
        pass
    # Some programs carry a table of constants after their footer (the noisy-deform foliage
    # vertex shaders, for one); the reflection then starts after it, at the first place it
    # reads cleanly.
    for at in range(k + 0x24, len(rec) - 0x18, 4):
        if rec[at:at + 4] == bytes(4) and struct.unpack_from('<I', rec, at - 4)[0] < 64:
            try:
                return _ps4_reflection(rec, shdr, k, at)
            except (ValueError, struct.error, IndexError):
                continue
    raise ValueError('no PSSL reflection after the program')


def _ps4_reflection(rec, shdr, k, at):
    """The reflection at rec[at:], its resource count just before it."""
    rest = rec[at:]
    out = {'gnm': rec[shdr:k + 0x20], 'resources': [], 'constants': {}, 'samplers': [],
           'inputs': [], 'outputs': [], 'reflection_at': at, 'after': rec[k + 0x1c:max(k + 0x1c, at - 4)]}

    nres = struct.unpack_from('<I', rec, at - 4)[0]
    nused = struct.unpack_from('<I', rest, 0)[0]
    nel = struct.unpack_from('<H', rest, 4)[0]
    nsamp, nin, nout = rest[8], rest[12], rest[13]
    o = 0x18
    for i in range(nres):
        slot, size, kind, count, first, name = struct.unpack_from('<6I', rest, o)
        out['resources'].append((slot, size, kind, _cstr(rest, o + 0x14 + name)))
        o += 0x18
    for i in range(nused):
        _cstr(rest, o + 0x1c + struct.unpack_from('<I', rest, o + 0x1c)[0])
        o += 0x20
    out['elements_at'] = o
    for i in range(nel):
        t, off, size, a, m1, z, m2, n1, n2 = struct.unpack_from('<9I', rest, o)
        name = _cstr(rest, o + 0x1c + n1)
        out['constants'].setdefault(name, (off, size, t))
        o += 0x24
    for i in range(nsamp):
        f = struct.unpack_from('<4I', rest, o)
        out['samplers'].append((f[2], _cstr(rest, o + 12 + f[3])))
        o += 16
    for key, n in (('inputs', nin), ('outputs', nout)):
        for i in range(n):
            t, sem, idx, res = rest[o:o + 4]
            a, b = struct.unpack_from('<2I', rest, o + 8)
            out[key].append((t, sem, idx, res, _cstr(rest, o + 12 + b)))
            o += 16
    return out

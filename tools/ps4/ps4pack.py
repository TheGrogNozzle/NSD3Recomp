#!/usr/bin/env python3
"""ps4pack.py: an optional PS4 pack for the Loose Files mod, built from your own copy of the
PS4 release (Reaper of Souls - Ultimate Evil Edition, CUSA00242).

Four parts, each on its own or together:

  --textures  the PS4's larger copies of 17,517 textures (most are twice the Switch's
              width and height), converted to the Switch's layout. About 3.4 GB.
  --video     the cutscenes' 1080p picture where the Switch's is smaller (720p or
              1280x544): 82 films, about 5.6 GB for one language.
  --sound     the cutscenes' 5.1 sound where the Switch's is stereo: 24 films. The other
              films' sound is encoded the same on both.
  --fonts     the PS4's glyph sets for 1080 and 2160 lines (the Switch's stop at 900),
              added to the game's fonts for English, Spanish and French. About 150 MB.

The counts are for the base game with update 1.47 (game 2.7.7, the Switch's version): --ps4
takes the folder holding both, reads the base game's archives, then the update's
replacements and its patches in version order.

Only films a chosen part makes better are written. A film is the PS4's as it is when
nothing else about it differs; otherwise the parts not chosen stay the Switch's and the
film is remuxed with ffmpeg (needed only then: the 5.1 films with --video or --sound
alone, and Acts II to IV's first interstitials, where the Switch's add two sound tracks
at the end that no hero hears). Without the update, the PS4 has no films for the
Necromancer or the Diablo 1 event; those stay the Switch's. Sound effects and music are not in the pack: the PS4's
sound effects are ATRAC9 at about half the Switch's bit rate, and its music files are the
Switch's.

Everything written is listed in ps4pack.txt in the output folder. A later run writes the
parts it is given and deletes the files of parts left out this time; --remove deletes all
of them. A file already in the folder that the pack did not write (a ported 1.0 arena's,
say) is left alone and reported.

    python3 tools/ps4/ps4pack.py --ps4 /path/to/PS4 --textures --video --sound

How the PS4's textures are stored: each one has the same definition as the Switch's (version
66, the same formats and frames), but its image is the bare mip chain, largest first, with
no NVN package. Each level is in 8x8-block tiles, the blocks inside a tile in Morton (Z)
order and the tiles in row order, and each level is padded to a whole number of tiles. The
Switch's copy usually drops the top level (dwMipMapLevelMin 1); the pack keeps the Switch's
definition, sets the PS4's size and levels and writes them as an NVN package
(tools/port10/texture.py). Before a texture is used, its 64-pixel level is compared with the
Switch's: the ones whose picture differs (baked lighting masks, mostly) are left out.
"""
import argparse
import functools
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO, 'tools', 'port10'))
import texture as T  # noqa: E402
from cpk import CPK  # noqa: E402

ARCHIVES = ['Act1', 'Act2', 'Act3', 'Act4', 'Act5', 'ClientCommon', 'Common', 'CoreCommon', 'ServerCommon']
B = 0x10                      # the file header before the definition
# Texture formats the pack converts: (pixels per block side, bytes per block, NVN format).
# 9 and 10 DXT1, 11 DXT3, 12 DXT5, 43 a two-channel normal map in 16-byte blocks; 0 is
# uncompressed 8-bit RGBA (the PS4 stores it B,G,R,A). The NVN formats are the ones the
# Switch's own files use for each.
FORMATS = {9: (4, 8, 0x42), 10: (4, 8, 0x42), 11: (4, 16, 0x43), 12: (4, 16, 0x44), 43: (4, 16, 0x44),
           0: (1, 4, 0x25), 23: (1, 1, 0x01)}   # 23: a font atlas, one 8-bit channel
LEVEL_ALIGN = 0x100           # each PS4 level starts on a 256-byte boundary
MANIFEST = 'ps4pack.txt'
MAX_DIFF = 8.0                # mean colour difference (0-255) above which a picture "differs"


# --- archives ---------------------------------------------------------------------------

class Archives:
    """Opened CPKs, and which archive holds each name (the Switch's patches over its base)."""

    def __init__(self):
        self.open = {}

    def cpk(self, path):
        if path not in self.open:
            c = CPK(path)
            c.index = {n.lower(): i for i, n in enumerate(c.names)}
            self.open[path] = c
        return self.open[path]

    def read(self, path, name):
        return self.cpk(path).find(name)

    def head(self, path, name, size=0x80):
        c = self.cpk(path)
        _, sz, _, li = c.info(c.index[name.lower()])
        return c.read_at(c.loc.get(li * c.lb, c.lb), min(sz, size))

    def size(self, path, name):
        c = self.cpk(path)
        return c.info(c.index[name.lower()])[1]


def game_folders(paths):
    """The game folders under each path, base game first: a path holding CPKs/ is one; a path
    without one gives each folder inside it that holds CPKs/ (a base game and its update side
    by side), the ones holding an Update/ folder (patches) last."""
    out = []
    for p in paths:
        if os.path.isdir(os.path.join(p, 'CPKs')):
            out.append(p)
            continue
        subs = sorted(os.path.join(p, d) for d in os.listdir(p) if os.path.isdir(os.path.join(p, d, 'CPKs')))
        out += sorted(subs, key=lambda d: os.path.isdir(os.path.join(d, 'Update', 'CPKs')))
    return out


def patch_order(f):
    """Patch2_6_10b.cpk -> ((2, 6, 10, 'b'), 0); a language's patch (enUS_Patch...) after."""
    lang, _, rest = f[:-4].rpartition('Patch')
    key = []
    for x in rest.split('_'):
        digits = x.rstrip('abcdefghijklmnopqrstuvwxyz')
        key.append((int(digits) if digits else 0, x[len(digits):]))
    return key, 1 if lang else 0


def game_files(arc, folders, prefix, archive, locale=None):
    """{lower name: (archive path, name)} for names under prefix: each base archive that
    archive(file name) accepts, a later folder's copy of an archive replacing an earlier's
    (an update's CPKs/), then the patches in Update/CPKs (and the language's, with locale)
    in version order, a later one's copy of a name winning."""
    def add(out, path):
        for n in arc.cpk(path).names:
            if n.lower().startswith(prefix):
                out[n.lower()] = (path, n)

    out, bases, patches = {}, {}, {}
    for d in folders:
        for f in os.listdir(os.path.join(d, 'CPKs')):
            if f.endswith('.cpk') and archive(f[:-4]):
                bases[f] = os.path.join(d, 'CPKs', f)
        upd = os.path.join(d, 'Update', 'CPKs')
        if os.path.isdir(upd):
            for f in os.listdir(upd):
                if f.endswith('.cpk') and (f.startswith('Patch') or (locale and f.lower().startswith(locale.lower() + '_patch'))):
                    patches[f] = os.path.join(upd, f)
    for f in sorted(bases):
        add(out, bases[f])
    for f in sorted(patches, key=patch_order):
        add(out, patches[f])
    return out


def cutscene_archive(locale):
    return lambda a: a.lower().startswith(locale.lower() + '_') and 'cutscene' in a.lower()


# --- textures ---------------------------------------------------------------------------

def _morton(i):
    x = y = 0
    for b in range(3):
        x |= ((i >> (2 * b)) & 1) << b
        y |= ((i >> (2 * b + 1)) & 1) << b
    return x, y


MORTON = [_morton(i) for i in range(64)]


def untile(data, bw, bh, bb):
    """One PS4 level (8x8-element tiles, Morton inside; an element is a block or, uncompressed,
    a pixel) -> elements in row order."""
    tw, th = (bw + 7) // 8, (bh + 7) // 8
    src = np.frombuffer(data, np.uint8)[:tw * th * 64 * bb].reshape(th, tw, 64, bb)
    out = np.empty((th * 8, tw * 8, bb), np.uint8)
    for i, (x, y) in enumerate(MORTON):
        out[y::8, x::8] = src[:, :, i]
    return out[:bh, :bw].tobytes()


@functools.lru_cache(None)
def _swizzle_map(row_bytes, rows):
    """For each 16 bytes of a Switch block-linear level, which 16 of the plain rows (or -1)."""
    bh = T._block_height(rows)
    ta = T._align(row_bytes, 64) // 64
    bk = 512 * bh
    size = T._align(row_bytes, 64) * T._align(rows, 8 * bh)
    idx = np.full(size // 16, -1, np.int64)
    ys, xs = np.meshgrid(np.arange(rows), np.arange(0, row_bytes, 16), indexing='ij')
    tr = ys // 8
    at = ((tr // bh) * ta * bk + (tr % bh) * 512 + (xs // 64) * bk + ((xs % 64) // 32) * 256
          + ((ys % 8) // 2) * 64 + ((xs % 32) // 16) * 32 + (ys % 2) * 16)
    idx[at.ravel() // 16] = (ys * row_bytes + xs).ravel() // 16
    return idx, size


def swizzle(plain, row_bytes, rows, _slow=T.swizzle):
    """texture.swizzle, with numpy (the same bytes; rows of 8 bytes go the slow way)."""
    if row_bytes % 16:
        return _slow(plain, row_bytes, rows)
    idx, size = _swizzle_map(row_bytes, rows)
    src = np.frombuffer(plain, np.uint8).reshape(-1, 16)
    out = np.zeros((size // 16, 16), np.uint8)
    used = idx >= 0
    out[used] = src[idx[used]]
    return out.tobytes()


def deswizzle(data, row_bytes, rows):
    idx, size = _swizzle_map(row_bytes, rows) if row_bytes % 16 == 0 else (None, 0)
    if idx is None:  # 8-byte rows: a 4-pixel-wide DXT1 level, too small to compare
        return None
    src = np.frombuffer(data, np.uint8)[:size].reshape(-1, 16)
    out = np.zeros((row_bytes * rows // 16, 16), np.uint8)
    used = idx >= 0
    out[idx[used]] = src[used]
    return out.tobytes()


def colours(blocks, bw, bh, bb):
    """The colour part of DXT blocks -> (bh*4, bw*4, 3) float pixels."""
    a = np.frombuffer(blocks, np.uint8)[:bw * bh * bb].reshape(bh, bw, bb).astype(np.uint32)
    o = bb - 8
    c0 = a[..., o] | (a[..., o + 1] << 8)
    c1 = a[..., o + 2] | (a[..., o + 3] << 8)
    sel = a[..., o + 4] | (a[..., o + 5] << 8) | (a[..., o + 6] << 16) | (a[..., o + 7] << 24)

    def rgb(c):
        return np.stack([((c >> 11) & 31) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31], -1)
    p0, p1 = rgb(c0), rgb(c1)
    pal = np.stack([p0, p1, (2 * p0 + p1) / 3, (p0 + 2 * p1) / 3], 2)
    out = np.empty((bh, 4, bw, 4, 3))
    for y in range(4):
        for x in range(4):
            s = (sel >> (2 * (y * 4 + x))) & 3
            out[:, y, :, x] = np.take_along_axis(pal, s[..., None, None].repeat(3, -1), 2)[:, :, 0]
    return out.reshape(bh * 4, bw * 4, 3)


def pixels(fmt, plain, ew, eh):
    """A level's colour as (rows, columns, 3) floats, for comparing two copies."""
    dim, bb, _ = FORMATS[fmt]
    if dim == 4:
        return colours(plain, ew, eh, bb)
    return np.frombuffer(plain, np.uint8)[:ew * eh * bb].reshape(eh, ew, bb)[..., :3].astype(float)


def ps4_levels(d):
    """The PS4 texture's levels as [(width, height, plain elements)], or None."""
    fmt, w, h, _, _, _, lo, hi = struct.unpack_from('<8I', d, B + 0x10)
    off, size = struct.unpack_from('<2I', d, B + 0x30)
    payload = d[B + off:B + off + size]
    dim, bb, _ = FORMATS[fmt]
    at, levels = 0, []
    for i in range(hi - lo + 1):
        lw, lh = max(w >> i, 1), max(h >> i, 1)
        ew, eh = (lw + dim - 1) // dim, (lh + dim - 1) // dim
        n = ((ew + 7) // 8) * ((eh + 7) // 8) * 64 * bb
        n = (n + LEVEL_ALIGN - 1) // LEVEL_ALIGN * LEVEL_ALIGN
        if at + n > len(payload):
            return None
        plain = untile(payload[at:at + n], ew, eh, bb)
        if fmt == 0:  # B,G,R,A -> the Switch's R,G,B,A
            a = np.frombuffer(plain, np.uint8).reshape(-1, 4)
            plain = a[:, [2, 1, 0, 3]].tobytes()
        levels.append((lw, lh, plain))
        at += n
    return levels if at == len(payload) else None


def switch_level(d, width):
    """The Switch texture's level of that width as (width, height, plain elements), or None."""
    off, size = struct.unpack_from('<2I', d, B + 0x30)
    pkg = d[B + off:B + off + size]
    if pkg[:4] != b'DFvN':
        return None
    hdr = pkg[0x34:]
    _, _, w, h, _, _, _, n, _ = struct.unpack_from('<QIIIIIIII', hdr)
    offsets = struct.unpack_from('<17I', hdr, 0x28)[:n]
    data_at = struct.unpack_from('<Q', pkg, 0x34 + 0x78 + 0x10)[0] + 0x34 + 0x78
    dim, bb, _ = FORMATS[struct.unpack_from('<I', d, B + 0x10)[0]]
    for i in range(n):
        lw, lh = max(w >> i, 1), max(h >> i, 1)
        if lw == width:
            plain = deswizzle(pkg[data_at + offsets[i]:], (lw + dim - 1) // dim * bb, (lh + dim - 1) // dim)
            return None if plain is None else (lw, lh, plain)
    return None


def package(fmt, width, height, levels):
    """Plain levels, largest first -> an NVN texture package (tools/port10/texture.py's,
    for any of FORMATS, with the layout word the Switch's own files have: log2 of the first
    level's block height)."""
    dim, bb, nvn = FORMATS[fmt]
    data, offsets = bytearray(), []
    for i, plain in enumerate(levels):
        w, h = max(width >> i, 1), max(height >> i, 1)
        offsets.append(len(data))
        data += swizzle(plain, (w + dim - 1) // dim * bb, (h + dim - 1) // dim)
    layout = T._block_height((height + dim - 1) // dim).bit_length() - 1
    header = struct.pack('<QIIIIIIII17I', len(data), T.DATA_ALIGN, width, height, 1, 1, nvn,
                         len(levels), len(data), *(offsets + [0] * (17 - len(offsets))))
    header += struct.pack('<Iii', layout, 0x10007, 0)
    out = bytearray(struct.pack('<4sIII', b'DFvN', 0x10, 1, 1))
    out += T._block_header(0x78, 0x24, 2, 0) + header
    at = len(out)
    start = T._align(at + 0x24, T.DATA_ALIGN)
    out += T._block_header(len(data), start - at, 3, 1)
    out += b'\0' * (start - len(out)) + data
    out += T._block_header(0x18, 0x24, 5, 2) + struct.pack('<6I', 0, 0, 1, 1, 0, 0)
    return bytes(out)


def convert_texture(p, n):
    """PS4 and Switch texture files -> (the Switch's at the PS4's size, note) or (None, why)."""
    fmt, w, h, faces = struct.unpack_from('<4I', p, B + 0x10)
    if fmt not in FORMATS:
        return None, 'format %d not converted' % fmt
    if faces != 1:
        # Only the first face of a PS4 cube map is a plain image; the rest are laid out
        # some other way. They are small lighting (irradiance) maps, so little is lost.
        return None, 'cube map not converted'
    if struct.unpack_from('<I', n, B + 0x10)[0] != fmt:
        return None, 'the Switch has another format'
    if struct.unpack_from('<I', p, B + 0x210)[0] != struct.unpack_from('<I', n, B + 0x210)[0]:
        return None, 'a different number of frames'
    levels = ps4_levels(p)
    if levels is None:
        return None, 'image size not as expected'
    dim = FORMATS[fmt][0]
    if dim == 4:
        levels = [lv for lv in levels if lv[0] >= 4 and lv[1] >= 4]  # 2.7.7 stops at 4x4
    nw, nh = struct.unpack_from('<2I', n, B + 0x14)
    cw = min(nw, 64)
    ref = switch_level(n, cw)
    mine = next((lv for lv in levels if lv[0] == cw), None)
    if ref is None or mine is None or ref[1] != mine[1]:
        return None, 'no level to compare'
    ew, eh = (cw + dim - 1) // dim, (ref[1] + dim - 1) // dim
    diff = float(np.abs(pixels(fmt, ref[2], ew, eh) - pixels(fmt, mine[2], ew, eh)).mean())
    if diff > MAX_DIFF:
        return None, 'picture differs (%.1f)' % diff
    off, size = struct.unpack_from('<2I', n, B + 0x30)
    if B + off + size != len(n):
        return None, 'image not last in the file'
    pkg = package(fmt, w, h, [lv[2] for lv in levels])
    d = bytearray(n[:B + off]) + pkg
    struct.pack_into('<8I', d, B + 0x10, fmt, w, h, 1, 1, 0, 0, len(levels) - 1)
    struct.pack_into('<2I', d, B + 0x30, off, len(pkg))
    return bytes(d), '%dx%d -> %dx%d' % (nw, nh, w, h)


def build_textures(arc, ps4, romfs, out, write, log):
    nx = game_files(arc, [romfs], 'textures\\', ARCHIVES.__contains__)
    ps = game_files(arc, ps4, 'textures\\', ARCHIVES.__contains__)
    done = skipped = 0
    reasons = {}
    for k in sorted(ps):
        if k in nx:
            pp, name = ps[k]
            ph = arc.head(pp, name)
            nh = arc.head(*nx[k])
            pw, phh = struct.unpack_from('<2I', ph, B + 0x14)
            nw, nhh = struct.unpack_from('<2I', nh, B + 0x14)
            if pw < nw or phh < nhh or (pw, phh) == (nw, nhh):
                continue
            sno = struct.unpack_from('<i', nh, B)[0]
            if struct.unpack_from('<i', ph, B)[0] != sno:
                why = 'a different SNO'
                d = None
            else:
                d, why = convert_texture(arc.read(pp, name), arc.read(*nx[k]))
            log.write('%s %d %s\n' % (name, sno, why))
            if d is None:
                skipped += 1
                key = why.split(' (')[0]
                reasons[key] = reasons.get(key, 0) + 1
                continue
            if write('Textures/%d.tex' % sno, d):
                done += 1
            if (done + skipped) % 1000 == 0:
                print('  textures: %d' % (done + skipped), flush=True)
    print('textures: %d written, %d left out (%s)' % (
        done, skipped, ', '.join('%s %d' % kv for kv in sorted(reasons.items(), key=lambda kv: -kv[1]))))


# --- fonts ------------------------------------------------------------------------------

# FontDefinition (X/Client/Definitions/FontDefinition.h), from the start of the body.
FONT_FIXED = 0xd8
FONT_TEXTURE = 0x28           # FontConsoleTexture
FONT_POINT = 0x58             # FontPointSizeData
FONT_CHAR = 0x18              # FontChar
FONT_LOCALES = ('enUS', 'esMX', 'frFR')
PS4_FONT_SETS = 0x18          # the PS4's sets: 1080 lines (1 << 3) and 2160 (1 << 4)


def merge_font(p, n):
    """PS4 and Switch font files -> (the Switch's with the PS4's 1080- and 2160-line sets
    added, note) or (None, why).

    A font holds sets of ready-made glyphs, each for a display height (dwResolutionFlags):
    the Switch's are for 720 and 900 lines, the PS4's for 1080 and 2160. The game draws text
    from the set for the height it draws at (FontDefinition.cpp), so the merged font keeps the
    Switch's sets and adds the PS4's: their atlases (8-bit images, untiled as the textures
    are and written as NVN packages) after the Switch's in the texture table, their point
    sizes merged into the Switch's in size order (the lookup walks them in order), each glyph's
    texture index moved past the Switch's atlases. The Switch's header and font-wide fields
    are kept."""
    pb, nb = p[B:], n[B:]
    if struct.unpack_from('<i', pb, 0)[0] != struct.unpack_from('<i', nb, 0)[0]:
        return None, 'a different SNO'
    if pb[0xc:0xa8] != nb[0xc:0xa8]:
        return None, 'the font-wide fields differ'

    def tables(b):
        to, _ = struct.unpack_from('<2I', b, 0xa8)
        nt, npt = struct.unpack_from('<2I', b, 0xb8)
        po, _ = struct.unpack_from('<2I', b, 0xc0)
        return ([bytearray(b[to + i * FONT_TEXTURE:to + (i + 1) * FONT_TEXTURE]) for i in range(nt)],
                [bytearray(b[po + i * FONT_POINT:po + (i + 1) * FONT_POINT]) for i in range(npt)])
    ntex, npts = tables(nb)
    ptex, ppts = tables(pb)
    def sets(texs, pts):  # dwResolutionFlags of each atlas and each point size
        return [struct.unpack_from('<I', t, 0)[0] for t in texs] + [struct.unpack_from('<I', pt, 0x20)[0] for pt in pts]
    if any(f & PS4_FONT_SETS for f in sets(ntex, npts)):
        return None, 'the Switch font already has 1080- or 2160-line sets'
    if any(f & ~PS4_FONT_SETS for f in sets(ptex, ppts)):
        return None, 'the PS4 font has sets other than 1080 and 2160 lines'

    blobs = []                  # (record, field offset, bytes): SerializeData to relocate

    for t in ntex:
        do, ds = struct.unpack_from('<2I', t, 0x10)
        fo, fs = struct.unpack_from('<2I', t, 0x20)
        blobs += [(t, 0x10, nb[do:do + ds]), (t, 0x20, nb[fo:fo + fs])]
    for t in ptex:
        _, fmt, w, h, do, ds = struct.unpack_from('<6I', t, 0)
        fo, fs = struct.unpack_from('<2I', t, 0x20)
        if fmt != 23 or ds != ((w + 7) // 8) * ((h + 7) // 8) * 64:
            return None, 'an atlas not as expected (format %d, %dx%d, %d bytes)' % (fmt, w, h, ds)
        blobs += [(t, 0x10, package(23, w, h, [untile(pb[do:do + ds], w, h, 1)])), (t, 0x20, pb[fo:fo + fs])]

    def point_blobs(pt, b, shift):
        nch = struct.unpack_from('<I', pt, 0x24)[0]
        co, cs = struct.unpack_from('<2I', pt, 0x28)
        if cs != nch * FONT_CHAR:
            raise ValueError('a glyph table not as expected')
        chars = bytearray(b[co:co + cs])
        if shift:
            for i in range(nch):  # a glyph with no image (INVALID_SNO) has index -1
                idx, = struct.unpack_from('<h', chars, i * FONT_CHAR + 0x10)
                if idx >= 0:
                    struct.pack_into('<h', chars, i * FONT_CHAR + 0x10, idx + shift)
        ko, ks = struct.unpack_from('<2I', pt, 0x40)
        return [(pt, 0x28, bytes(chars)), (pt, 0x40, b[ko:ko + ks])]
    try:
        for pt in npts:
            blobs += point_blobs(pt, nb, 0)
        for pt in ppts:
            blobs += point_blobs(pt, pb, len(ntex))
    except ValueError as e:
        return None, str(e)

    textures = ntex + ptex
    points = sorted(npts + ppts, key=lambda pt: struct.unpack_from('<f', pt, 0x54)[0])
    to = FONT_FIXED
    po = to + len(textures) * FONT_TEXTURE
    at = po + len(points) * FONT_POINT          # dwCustomDataOffset: the part read in one go
    body = bytearray(nb[:FONT_FIXED])
    struct.pack_into('<2I', body, 0xa8, to, len(textures) * FONT_TEXTURE)
    struct.pack_into('<2I', body, 0xb8, len(textures), len(points))
    struct.pack_into('<2I', body, 0xc0, po, len(points) * FONT_POINT)
    struct.pack_into('<I', body, 0xd0, at)
    data = bytearray()
    for rec, field, blob in blobs:
        if blob:
            data += b'\0' * (-(at + len(data)) % 16)
            struct.pack_into('<2I', rec, field, at + len(data), len(blob))
            data += blob
        else:
            struct.pack_into('<2I', rec, field, 0, 0)
    for t in textures:
        body += t
    for pt in points:
        body += pt
    body += data
    return bytes(n[:B]) + bytes(body), '%d+%d atlases, %d+%d point sizes' % (len(ntex), len(ptex), len(npts), len(ppts))


def build_fonts(arc, ps4, romfs, out, write, log):
    """Each font, merged, for each of the PS4's languages as Font/<locale>/<sno>.fnt (the
    loose folder's copy for one language; the game's localized fonts share one number)."""
    nx = game_files(arc, [romfs], 'font\\', ARCHIVES.__contains__)
    done = skipped = 0
    for locale in FONT_LOCALES:
        mine = locale.lower() + '_'
        ps = game_files(arc, ps4, 'font\\', lambda a: a in ARCHIVES or a.lower().startswith(mine), locale)
        for k in sorted(ps):
            src = nx.get('%s|%s' % (k, locale.lower())) or nx.get(k)
            if src is None:
                continue
            n = arc.read(*src)
            d, why = merge_font(arc.read(*ps[k]), n)
            log.write('%s %s %s\n' % (locale, ps[k][1], why))
            if d is None:
                skipped += 1
                continue
            folder = src[1].split('\\')[0]
            if write('%s/%s/%d.fnt' % (folder, locale, struct.unpack_from('<i', n, B)[0]), d):
                done += 1
    print('fonts: %d written (%s), %d left out' % (done, ', '.join(FONT_LOCALES), skipped))


# --- cutscenes --------------------------------------------------------------------------

def ogg_streams(data):
    """[(serial, kind)] of an Ogg file's streams in order; kind is theora, vorbis or other."""
    out, i = [], 0
    while True:
        i = data.find(b'OggS', i)
        if i < 0 or i + 27 > len(data):
            return out
        flags, serial, nseg = data[i + 5], int.from_bytes(data[i + 14:i + 18], 'little'), data[i + 26]
        if not flags & 2:
            return out
        body = data[i + 27 + nseg:i + 27 + nseg + 8]
        out.append((serial, 'theora' if body[1:7] == b'theora' else 'vorbis' if body[1:7] == b'vorbis' else 'other'))
        i += 27 + nseg + sum(data[i + 27:i + 27 + nseg])


def picture_size(data):
    """The Theora picture's (width, height)."""
    i = data.find(b'\x80theora')
    return struct.unpack_from('>I', data, i + 14)[0] >> 8, struct.unpack_from('>I', data, i + 17)[0] >> 8


def sound_format(data):
    """The first Vorbis track's (channels, nominal bit rate)."""
    i = data.find(b'\x01vorbis')
    return data[i + 11], struct.unpack_from('<i', data, i + 20)[0]


def remux(picture_from, tracks, dst):
    """An Ogg film from the picture of one file and sound tracks taken in order from
    [(file, track number)]."""
    files = [picture_from] + sorted({f for f, _ in tracks} - {picture_from})
    cmd = ['ffmpeg', '-v', 'error', '-y']
    for f in files:
        cmd += ['-i', f]
    cmd += ['-map', '0:v:0']
    for f, n in tracks:
        cmd += ['-map', '%d:a:%d' % (files.index(f), n)]
    subprocess.run(cmd + ['-c', 'copy', '-f', 'ogg', dst], check=True)


def build_cutscenes(arc, ps4, romfs, out, write, log, locale, video, sound):
    prefix = 'data_d3\\locale\\%s\\cutscenes\\' % locale.lower()
    nx = game_files(arc, [romfs], prefix, cutscene_archive(locale), locale)
    ps = game_files(arc, ps4, prefix, cutscene_archive(locale), locale)
    if not ps:
        print('cutscenes: the PS4 folder has none for %s' % locale)
        return
    what = 'picture and sound' if video and sound else 'picture' if video else 'sound'
    done = same = skipped = 0
    with tempfile.TemporaryDirectory() as tmp:
        for k in sorted(ps):
            if k not in nx:
                continue
            name = nx[k][1]
            rel = name.replace('\\', '/')
            pd = arc.read(*ps[k])
            nd = arc.read(*nx[k])
            pk = [s[1] for s in ogg_streams(pd) if s[1] != 'other']
            nk = [s[1] for s in ogg_streams(nd) if s[1] != 'other']
            # The game picks a film's sound track by its place among the Vorbis streams
            # (one per class and sex in the interstitials). The PS4's line up with the
            # Switch's, which adds two at the end of three films (Act II to IV's first;
            # no hero hears those, as the Crusader and Necromancer have their own films):
            # those are kept from the Switch's.
            pv, nv = pk.count('vorbis'), nk.count('vorbis')
            if pk.count('theora') != 1 or nk.count('theora') != 1 or pv == 0 or pv > nv:
                log.write('%s left out: streams %s / %s\n' % (name, pk, nk))
                skipped += 1
                continue
            (pw, ph), (nw, nh) = picture_size(pd), picture_size(nd)
            (pc, pb), (nc, nb) = sound_format(pd), sound_format(nd)
            better_picture, worse_picture = pw * ph > nw * nh, pw * ph < nw * nh
            better_sound, worse_sound = (pc, pb) > (nc, nb), (pc, pb) < (nc, nb)
            note = '%dx%d %d ch %d kbit/s -> %dx%d %d ch %d kbit/s' % (nw, nh, nc, nb // 1000, pw, ph, pc, pb // 1000)
            if not ((video and better_picture) or (sound and better_sound)):
                log.write('%s not better for %s (%s)\n' % (name, what, note))
                same += 1
                continue
            # Each part is the PS4's when it was asked for and is better, or when it is the
            # same on both; otherwise it stays the Switch's.
            ps4_picture = (video and better_picture) or not (better_picture or worse_picture)
            ps4_sound = (sound and better_sound) or not (better_sound or worse_sound)
            if ps4_picture and ps4_sound and pv == nv:
                data = pd
            else:
                if not shutil.which('ffmpeg'):
                    sys.exit('%s: mixing the two versions\' films needs ffmpeg' % name)
                a, b, c = (os.path.join(tmp, x) for x in ('ps4.ogv', 'nx.ogv', 'out.ogv'))
                open(a, 'wb').write(pd)
                open(b, 'wb').write(nd)
                tracks = [(a if ps4_sound else b, i) for i in range(pv)] + [(b, i) for i in range(pv, nv)]
                remux(a if ps4_picture else b, tracks, c)
                data = open(c, 'rb').read()
                kept = [x for x, y in (('picture', ps4_picture), ('sound', ps4_sound)) if not y]
                if nv > pv:
                    kept.append('last %d tracks' % (nv - pv))
                note += ' (the Switch\'s %s)' % ', '.join(kept)
            log.write('%s %s\n' % (name, note))
            if write(rel, data):
                done += 1
    print('cutscenes (%s, %s): %d written, %d no better, %d left out; %d of the Switch\'s have no PS4 copy' % (
        locale, what, done, same, skipped, len(set(nx) - set(ps))))


# --- output -----------------------------------------------------------------------------

def read_manifest(out):
    path = os.path.join(out, MANIFEST)
    if not os.path.exists(path):
        return []
    return [line.rstrip('\n') for line in open(path) if line.strip() and not line.startswith('#')]


def delete(out, files):
    """Deletes those of the pack's files that are there, then the folders they leave empty."""
    gone = 0
    for rel in files:
        path = os.path.join(out, rel)
        if os.path.isfile(path):
            os.remove(path)
            gone += 1
    for rel in sorted({os.path.dirname(r) for r in files}, key=len, reverse=True):
        while rel and os.path.isdir(os.path.join(out, rel)) and not os.listdir(os.path.join(out, rel)):
            os.rmdir(os.path.join(out, rel))
            rel = os.path.dirname(rel)
    return gone


def remove(out):
    gone = delete(out, read_manifest(out))
    for extra in (MANIFEST, 'ps4pack_log.txt'):
        if os.path.exists(os.path.join(out, extra)):
            os.remove(os.path.join(out, extra))
    print('removed %d files the pack wrote from %s' % (gone, out))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--ps4', action='append', default=[],
                    help='your PS4 copy: its game folder holding CPKs/, or a folder holding the base game\'s and '
                         'the update\'s side by side; give it twice (base game first) for two folders elsewhere')
    ap.add_argument('--game', default=os.path.join(REPO, 'game', '2.7.7'), help='your 2.7.7 dump (default game/2.7.7)')
    ap.add_argument('--out', default=os.path.join(REPO, 'save', '2.7.7', 'loose'),
                    help='the Loose Files folder (default save/2.7.7/loose; D3_SNO_DIR if you set one)')
    ap.add_argument('--textures', action='store_true', help='the larger textures')
    ap.add_argument('--video', action='store_true', help='the cutscenes\' 1080p picture')
    ap.add_argument('--sound', action='store_true', help='the cutscenes\' 5.1 sound')
    ap.add_argument('--fonts', action='store_true', help='the fonts\' 1080- and 2160-line glyph sets')
    ap.add_argument('--locale', default='enUS', help='the cutscenes\' language (enUS, esMX or frFR; default enUS)')
    ap.add_argument('--remove', action='store_true', help='delete what the pack wrote to --out, and stop')
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    if a.remove:
        remove(out)
        return
    if not (a.textures or a.video or a.sound or a.fonts):
        ap.error('choose at least one of --textures, --video, --sound, --fonts')
    ps4 = game_folders(a.ps4)
    if not ps4:
        ap.error('--ps4 must name a folder holding CPKs/, or one holding such folders (base game and update)')
    print('PS4 folders: %s' % ', '.join(ps4))
    romfs = os.path.join(a.game, 'romfs')
    if not os.path.isdir(os.path.join(romfs, 'CPKs')):
        ap.error('%s has no romfs/CPKs' % a.game)
    os.makedirs(out, exist_ok=True)
    mine = set(read_manifest(out))
    written = set()
    kept = []

    def write(rel, data):
        path = os.path.join(out, rel)
        if os.path.exists(path) and rel not in mine:
            kept.append(rel)
            return False
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path + '.part', 'wb') as f:
            f.write(data)
        os.replace(path + '.part', path)
        written.add(rel)
        return True

    t0 = time.time()
    arc = Archives()
    with open(os.path.join(out, 'ps4pack_log.txt'), 'w') as log:
        if a.textures:
            build_textures(arc, ps4, romfs, out, write, log)
        if a.fonts:
            build_fonts(arc, ps4, romfs, out, write, log)
        if a.video or a.sound:
            build_cutscenes(arc, ps4, romfs, out, write, log, a.locale, a.video, a.sound)
    # Files from an earlier run that this one did not write (a part left out this time).
    delete(out, sorted(mine - written))
    with open(os.path.join(out, MANIFEST), 'w') as f:
        f.write('# Written by tools/ps4/ps4pack.py; --remove deletes these.\n')
        f.writelines(rel + '\n' for rel in sorted(written))
    if kept:
        print('%d files already in %s were not the pack\'s and were left alone (first: %s)' % (len(kept), out, kept[0]))
    print('done in %.0f s: %d files in %s' % (time.time() - t0, len(written), out))


if __name__ == '__main__':
    main()

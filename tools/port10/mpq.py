"""Reads the Diablo III 1.0.x PC patch archives (MPQ) and applies their binary deltas.

The patches from 1.0 (the discs) to 1.0.7 (build 14633) come as a folder of MPQ archives, one
per build in each of base/, enUS/, Win/ and Updates/. base/ and enUS/ hold the game's data
files: whole files for new ones, deletion markers for removed ones, and for changed ones a
"PTCH" delta (bsdiff, or a plain copy) to apply on top of an earlier version, which it names
by MD5. Applying every build in order to the disc's files gives the files as 1.0.7 had them.

    Patches(update_folder, groups).final("group\\name.ext", [the disc's copies]) -> (bytes, changed)

Patches lists the names the update touches in those top-level folders and works out any one
file's final version when asked. The archive format, from the MPQ format as StormLib
documents it: a 32-byte header; hash and block tables encrypted with the MPQ cipher; files
stored in sectors, each compressed (zlib, bzip2 or LZMA) and optionally encrypted.
"""
import bz2
import hashlib
import lzma
import pathlib
import re
import struct
import zlib

M = 0xffffffff

# The MPQ cipher's table.
_TABLE = [0] * 1280
_seed = 0x100001
for _i in range(256):
    for _j in range(5):
        _seed = (_seed * 125 + 3) % 0x2aaaab
        _hi = _seed & 0xffff
        _seed = (_seed * 125 + 3) % 0x2aaaab
        _TABLE[256 * _j + _i] = (_hi << 16) | (_seed & 0xffff)

# Block flags.
COMPRESS = 0x200
ENCRYPTED = 0x10000
FIX_KEY = 0x20000
PATCH_FILE = 0x100000
SINGLE_UNIT = 0x1000000
DELETE_MARKER = 0x2000000


def hash_string(s, kind):
    a, b = 0x7fed7fed, 0xeeeeeeee
    for ch in s.upper().encode("latin1"):
        a = _TABLE[256 * kind + ch] ^ ((a + b) & M)
        b = (ch + a + b * 33 + 3) & M
    return a


def decrypt(data, key):
    out = bytearray(data)
    b = 0xeeeeeeee
    for o in range(0, len(data) - 3, 4):
        b = (b + _TABLE[1024 + (key & 0xff)]) & M
        v = struct.unpack_from("<I", data, o)[0] ^ ((key + b) & M)
        struct.pack_into("<I", out, o, v)
        key = ((((~key << 21) + 0x11111111) | (key >> 11)) & M)
        b = (v + b * 33 + 3) & M
    return bytes(out)


def decompress(data):
    kind = data[0]
    if kind == 0x02:
        return zlib.decompress(data[1:])
    if kind == 0x10:
        return bz2.decompress(data[1:])
    if kind == 0x12:
        # LZMA as StormLib stores it: a byte of flags, 5 property bytes, then the 64-bit size.
        props, size = data[2:7], struct.unpack_from("<Q", data, 7)[0]
        filt = lzma._decode_filter_properties(lzma.FILTER_LZMA1, props)
        return lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[filt]).decompress(data[15:], size)
    raise ValueError("compression %#x is not supported" % kind)


class Archive:
    def __init__(self, path):
        self.path = pathlib.Path(path)
        self.build = int(re.findall(r"\d+", self.path.name)[-1])
        b = self.data = self.path.read_bytes()
        if b[:4] != b"MPQ\x1a":
            raise ValueError("%s is not an MPQ archive" % path)
        self.sector = 512 << struct.unpack_from("<H", b, 14)[0]
        ho, bo, hn, bn = struct.unpack_from("<4I", b, 16)
        hashes = decrypt(b[ho:ho + hn * 16], hash_string("(hash table)", 3))
        self.hashes = {}
        for a, c, _, _, i in struct.iter_unpack("<IIHHI", hashes):
            if i < bn:
                self.hashes[(a, c)] = i
        self.blocks = list(struct.iter_unpack("<4I", decrypt(b[bo:bo + bn * 16], hash_string("(block table)", 3))))

    def block(self, name):
        i = self.hashes.get((hash_string(name, 1), hash_string(name, 2)))
        return None if i is None else self.blocks[i]

    def read(self, name):
        """The file's stored bytes (for a patch file, its PTCH data)."""
        offset, packed, size, flags = self.block(name)
        d = self.data[offset:offset + packed]
        key = hash_string(name.split("\\")[-1], 3)
        if flags & FIX_KEY:
            key = ((key + offset) ^ size) & M
        if flags & PATCH_FILE and d:
            info_size = struct.unpack_from("<I", d)[0]
            size = struct.unpack_from("<I", d, 8)[0]  # the patch data's own size
            d = d[info_size:]
        if not d:
            return b""
        if flags & SINGLE_UNIT:
            if flags & ENCRYPTED:
                d = decrypt(d, key)
            return decompress(d) if flags & COMPRESS and len(d) < size else d
        if not flags & COMPRESS:
            return decrypt(d, key) if flags & ENCRYPTED else d
        count = (size + self.sector - 1) // self.sector
        table = d[:4 * (count + 1)]
        if flags & ENCRYPTED:
            table = decrypt(table, (key - 1) & M)
        offsets = struct.unpack("<%dI" % (count + 1), table)
        out = []
        for j, (s, e) in enumerate(zip(offsets, offsets[1:])):
            chunk = d[s:e]
            if flags & ENCRYPTED:
                chunk = decrypt(chunk, (key + j) & M)
            if len(chunk) < min(self.sector, size - j * self.sector):
                chunk = decompress(chunk)
            out.append(chunk)
        return b"".join(out)

    def names(self):
        return self.read("(listfile)").decode("latin1").splitlines()


def _add(old, diff):
    """bsdiff's add step: old + diff, byte by byte, modulo 256."""
    if not any(diff):
        return old
    try:
        import numpy
        return (numpy.frombuffer(old, numpy.uint8) + numpy.frombuffer(diff, numpy.uint8)).tobytes()
    except ImportError:
        return bytes((a + b) & 0xff for a, b in zip(old, diff))


def apply_patch(patch, base):
    """A PTCH file applied to base (whose MD5 it names) -> the new file."""
    if hashlib.md5(base).digest() != patch[24:40]:
        raise ValueError("the patch is for another version of the file")
    kind = patch[64:68]
    if kind == b"COPY":
        out = patch[68:]
    elif kind == b"BSD0":
        body = patch[68:]
        length = struct.unpack_from("<I", patch, 4)[0] - 68
        if len(body) != length:  # run-length packed: a count byte, then data or zeros
            unpacked, i = bytearray(), 4
            while i < len(body):
                n = body[i]
                i += 1
                k = (n & 0x7f) + 1
                if n & 0x80:
                    unpacked += body[i:i + k]
                    i += k
                else:
                    unpacked += bytes(k)
            body = bytes(unpacked)
        if body[:8] != b"BSDIFF40":
            raise ValueError("not a bsdiff patch")
        ctrl, diff_len, new_size = struct.unpack_from("<QQQ", body, 8)
        di, ei, pos, out = 32 + ctrl, 32 + ctrl + diff_len, 0, bytearray()
        for x, y, z in struct.iter_unpack("<III", body[32:32 + ctrl]):
            out += _add(base[pos:pos + x], body[di:di + x])
            out += body[ei:ei + y]
            di, ei = di + x, ei + y
            pos += x + (z if z < 0x80000000 else -(z & 0x7fffffff))
        if len(out) != new_size:
            raise ValueError("the patched file has the wrong size")
        out = bytes(out)
    else:
        raise ValueError("patch type %r is not supported" % kind)
    if hashlib.md5(out).digest() != patch[40:56]:
        raise ValueError("the patched file does not match the patch's MD5")
    return out


def archives(folder):
    """The update's data archives (base/ and enUS/), oldest build first."""
    folder = pathlib.Path(folder)
    found = [p for sub in ("base", "enUS") for p in (folder / sub).glob("*.MPQ")]
    return sorted((Archive(p) for p in found), key=lambda a: (a.build, a.path.parent.name != "base"))


def _same_body(a, b):
    """True when two SNO files differ at most in the header's version (bytes 4 to 8), which
    the patches change in every file they touch, leaving the contents alone."""
    return len(a) == len(b) and a[:4] == b[:4] and a[8:] == b[8:]


class Patches:
    """The update's files of some groups: which names it touches, and any one of them as
    1.0.7 has it, worked out when asked (the changed files run to gigabytes)."""

    def __init__(self, folder, groups):
        want = {g.lower() for g in groups}
        self.archives = archives(folder)
        self.newest = max(a.build for a in self.archives)
        self.versions = {}  # lowercase name -> [(archive, name)], oldest first
        for a in self.archives:
            for n in a.names():
                if n.split("\\")[0].lower() in want:
                    self.versions.setdefault(n.lower(), []).append((a, n))

    def name(self, key):
        """The name as the newest archive spells it."""
        return self.versions[key][-1][1]

    def final(self, key, disc_copies):
        """(bytes, changed) for the lowercase name key: its 1.0.7 contents (None if the
        update deletes it), and whether they differ from the disc's beyond the header's
        version. disc_copies: the disc's copies of it, bytes. A patch that cannot be applied
        raises ValueError."""
        seen = list(disc_copies)
        original = final = seen[0] if seen else None
        for a, n in self.versions.get(key, []):
            if a.block(n)[3] & DELETE_MARKER:
                final = None
                continue
            data = a.read(n)
            if data[:4] == b"PTCH":
                base = next((s for s in reversed(seen) if hashlib.md5(s).digest() == data[24:40]), None)
                if base is None:
                    raise ValueError("build %d patches a version of it that is not here" % a.build)
                final = apply_patch(data, base)
            else:
                final = data
            seen.append(final)
        changed = final is not None and (original is None or not _same_body(final, original))
        return final, changed

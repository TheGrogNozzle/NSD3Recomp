#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""zar.py: read a ZArchive (.zar), the format shadPS4 can run a dumped PS4 game from, so the
setup reads the player's PS4 copy from it as it would from the dumped folder (issue #50).

A path that goes through a .zar names a file or folder inside it: with the game kept as
D:/PS4/CUSA00242.zar, D:/PS4/CUSA00242.zar/CPKs/Act1.cpk is that archive inside it. The
functions below (isdir, isfile, exists, listdir, getsize, open_file) take any path, inside a
.zar or not, so code written for the dumped folder reads a .zar the same way. Nothing is
unpacked to disk and nothing is decrypted: a .zar holds a game the player dumped and decrypted
themselves, its files kept as they are, in 64 KiB blocks each compressed with zstd.

The format (github.com/Exzap/ZArchive, MIT-0): the blocks, an offset record for every 16
blocks (where the first block starts, then each block's size - 1; a size of 64 KiB means the
block is stored uncompressed), a table of names, the file tree (folders list their entries
side by side; the root is entry 0) and a footer at the end. Numbers are big-endian. The
game itself reads a .zar the same way (src/host/zar.cpp).

    python3 tools/ps4/zar.py ARCHIVE.zar [PATH]       lists a folder inside the archive
    python3 tools/ps4/zar.py --pack FOLDER OUT.zar    packs your dumped game folder into a .zar

zstd needs Python 3.14 (compression.zstd; the release brings it) or the zstandard package.
"""
import collections
import io
import os
import struct
import sys
import threading

BLOCK = 64 * 1024
PER_RECORD = 16
MAGIC = 0x169F52D6
VERSION1 = 0x61BF3A01
FOOTER = struct.Struct('>12Q32sQII')   # six (offset, size) sections, hash, total size, version, magic
RECORD = struct.Struct('>Q16H')
ENTRY = struct.Struct('>4I')
CACHE_BLOCKS = 64                    # 4 MiB of uncompressed blocks per archive


class ZarError(Exception):
    pass


def _zstd():
    """A function that turns one zstd frame into the 64 KiB block it holds; None without zstd."""
    try:
        from compression import zstd
        return zstd.decompress
    except ImportError:
        pass
    try:
        import zstandard
    except ImportError:
        return None
    d = zstandard.ZstdDecompressor()
    return lambda data: d.decompress(data, max_output_size=BLOCK)


def has_zstd():
    return _zstd() is not None


class Archive:
    """An opened .zar: its file tree, and its blocks read (and cached) as files ask for them."""

    def __init__(self, path):
        self.path = path
        self.f = open(path, 'rb')
        try:
            self._load()
        except BaseException:
            self.f.close()
            raise

    def _load(self):
        path = self.path
        self.lock = threading.Lock()
        self.f.seek(0, 2)
        size = self.f.tell()
        if size <= FOOTER.size:
            raise ZarError('%s is too small to be a ZArchive' % path)
        self.f.seek(size - FOOTER.size)
        footer = FOOTER.unpack(self.f.read(FOOTER.size))
        sections = [(footer[2 * i], footer[2 * i + 1]) for i in range(6)]
        total, version, magic = footer[13], footer[14], footer[15]
        if magic != MAGIC or version != VERSION1:
            raise ZarError('%s is not a ZArchive (.zar) file' % path)
        if total != size or any(o + n > size for o, n in sections):
            raise ZarError('%s is cut short or damaged (%d bytes, its footer says %d)' % (path, size, total))
        (self.data, self.data_size), records, names, tree = sections[:4]
        raw = self._read(*records)
        if len(raw) % RECORD.size or not raw:
            raise ZarError('%s: damaged block table' % path)
        self.records = [RECORD.unpack_from(raw, i) for i in range(0, len(raw), RECORD.size)]
        self.names = self._read(*names)
        raw = self._read(*tree)
        if len(raw) % ENTRY.size or not raw:
            raise ZarError('%s: damaged file tree' % path)
        self.tree = [ENTRY.unpack_from(raw, i) for i in range(0, len(raw), ENTRY.size)]
        if self.tree[0][0] & 0x80000000:
            raise ZarError('%s: its file tree has no root folder' % path)
        self.cache = collections.OrderedDict()
        self.unzstd = None
        self.children = {}

    def _read(self, offset, size):
        self.f.seek(offset)
        data = self.f.read(size)
        if len(data) != size:
            raise ZarError('%s is cut short' % self.path)
        return data

    def close(self):
        self.f.close()

    def _name(self, offset):
        offset &= 0x7FFFFFFF
        if offset == 0x7FFFFFFF or offset >= len(self.names):
            return ''
        n = self.names[offset] & 0x7F
        if self.names[offset] & 0x80:
            n |= self.names[offset + 1] << 7
            offset += 2
        else:
            offset += 1
        return self.names[offset:offset + n].decode('utf-8', 'replace')

    def _entries(self, node):
        """{lower name: (name, node)} of a folder's entries."""
        if node not in self.children:
            _, start, count, _ = self.tree[node]
            out = {}
            for i in range(start, min(start + count, len(self.tree))):
                name = self._name(self.tree[i][0])
                if name:
                    out[name.lower()] = (name, i)
            self.children[node] = out
        return self.children[node]

    def lookup(self, inner):
        """The node of a path inside the archive (any case, either slash), or None."""
        node = 0
        for part in inner.replace('\\', '/').split('/'):
            if not part or part == '.':
                continue
            if self.tree[node][0] & 0x80000000:
                return None
            found = self._entries(node).get(part.lower())
            if not found:
                return None
            node = found[1]
        return node

    def is_file(self, node):
        return node is not None and bool(self.tree[node][0] & 0x80000000)

    def listdir(self, node):
        return [name for name, _ in self._entries(node).values()]

    def file_range(self, node):
        """(offset in the uncompressed data, size) of a file's bytes."""
        _, low, size_low, high = self.tree[node]
        return low | ((high & 0xFFFF) << 32), size_low | ((high & 0xFFFF0000) << 16)

    def block(self, index):
        with self.lock:
            data = self.cache.get(index)
            if data is not None:
                self.cache.move_to_end(index)
                return data
            record = self.records[index // PER_RECORD] if index // PER_RECORD < len(self.records) else None
            if record is None:
                raise ZarError('%s: a file runs past the archive\'s blocks' % self.path)
            sizes = record[1:]
            at = record[0] + sum(s + 1 for s in sizes[:index % PER_RECORD])
            size = sizes[index % PER_RECORD] + 1
            if at + size > self.data_size:
                raise ZarError('%s: a block runs past the archive\'s data' % self.path)
            raw = self._read(self.data + at, size)
            if size == BLOCK:
                data = raw
            else:
                if self.unzstd is None:
                    self.unzstd = _zstd()
                    if self.unzstd is None:
                        raise ZarError('Reading a .zar needs Python 3.14 or the zstandard package; the release '
                                       'brings it.')
                data = self.unzstd(raw)
                if len(data) != BLOCK:
                    raise ZarError('%s: a damaged block' % self.path)
            self.cache[index] = data
            if len(self.cache) > CACHE_BLOCKS:
                self.cache.popitem(last=False)
            return data

    def read(self, node, at, count):
        start, size = self.file_range(node)
        count = max(0, min(count, size - at))
        out = bytearray()
        pos = start + at
        while len(out) < count:
            data = self.block(pos // BLOCK)
            offset = pos % BLOCK
            piece = data[offset:offset + count - len(out)]
            out += piece
            pos += len(piece)
        return bytes(out)


class ZarFile(io.RawIOBase):
    """A file inside a .zar, opened for reading: read, seek and tell as for open(path, 'rb')."""

    def __init__(self, archive, node, name):
        super().__init__()
        self.archive, self.node, self.name = archive, node, name
        self.size = archive.file_range(node)[1]
        self.pos = 0

    def readable(self):
        return True

    def seekable(self):
        return True

    def seek(self, offset, whence=0):
        self.pos = max(0, offset if whence == 0 else self.pos + offset if whence == 1 else self.size + offset)
        return self.pos

    def tell(self):
        return self.pos

    def readinto(self, buffer):
        data = self.archive.read(self.node, self.pos, len(buffer))
        buffer[:len(data)] = data
        self.pos += len(data)
        return len(data)

    def read(self, count=-1):
        if count is None or count < 0:
            count = max(0, self.size - self.pos)
        data = self.archive.read(self.node, self.pos, count)
        self.pos += len(data)
        return data

    def readall(self):
        return self.read(-1)


_open = {}
_open_lock = threading.Lock()


def archive(path):
    """The opened Archive of a .zar (opened once and kept while the file stays the same)."""
    st = os.stat(path)
    key = (os.path.normcase(os.path.abspath(path)), st.st_size, st.st_mtime_ns)
    with _open_lock:
        if key not in _open:
            for old in [k for k in _open if k[0] == key[0]]:
                _open.pop(old).close()
            _open[key] = Archive(path)
        return _open[key]


def close_all():
    """Closes every archive opened so far."""
    with _open_lock:
        for a in _open.values():
            a.close()
        _open.clear()


def is_zar(path):
    """Whether `path` is a .zar file itself."""
    return str(path).lower().endswith('.zar') and os.path.isfile(path)


def split(path):
    """(the .zar, the path inside it) for a path that goes through a .zar file, else None. The
    archive itself gives (it, '')."""
    path = os.fspath(path)
    low = path.lower()
    at = 0
    while True:
        at = low.find('.zar', at)
        if at < 0:
            return None
        end = at + 4
        if end == len(path) or path[end] in '/\\':
            outer = path[:end]
            if os.path.isfile(outer):
                return outer, path[end + 1:]
        at = end


def _find(path):
    """(Archive, node) for a path inside a .zar (node None when it is not there), or None for
    a path that goes through no .zar."""
    parts = split(path)
    if not parts:
        return None
    try:
        a = archive(parts[0])
    except (OSError, ZarError):
        return None
    return a, a.lookup(parts[1])


def isdir(path):
    found = _find(path)
    if found is None:
        return os.path.isdir(path)
    a, node = found
    return node is not None and not a.is_file(node)


def isfile(path):
    found = _find(path)
    if found is None:
        return os.path.isfile(path)
    return found[0].is_file(found[1])


def exists(path):
    found = _find(path)
    return os.path.exists(path) if found is None else found[1] is not None


def listdir(path):
    found = _find(path)
    if found is None:
        return os.listdir(path)
    a, node = found
    if node is None or a.is_file(node):
        raise NotADirectoryError(path)
    return a.listdir(node)


def getsize(path):
    found = _find(path)
    if found is None:
        return os.path.getsize(path)
    a, node = found
    if not a.is_file(node):
        raise FileNotFoundError(path)
    return a.file_range(node)[1]


def open_file(path):
    """open(path, 'rb'), for a path inside a .zar too."""
    found = _find(path)
    if found is None:
        return open(path, 'rb')
    a, node = found
    if not a.is_file(node):
        raise FileNotFoundError(path)
    return ZarFile(a, node, os.fspath(path))


def write(path, files, compress=None):
    """Writes a .zar holding `files` ({'CPKs/Act1.cpk': bytes or the path of a file, ...}), as
    Exzap's writer lays it out (its integrity hash included), reading each file in pieces so a
    whole game fits: for the tests, which make small made-up archives (no game data), and for
    pack(). `compress` turns a 64 KiB block into a zstd frame (default: zstd level 6)."""
    import hashlib
    if compress is None:
        try:
            from compression import zstd
            compress = lambda b: zstd.compress(b, 6)  # noqa: E731
        except ImportError:
            import zstandard
            compress = zstandard.ZstdCompressor(level=6).compress
    root = {}
    for name in files:
        parts = [p for p in name.replace('\\', '/').split('/') if p]
        node = root
        for p in parts[:-1]:
            node = node.setdefault(p, {})
        node[parts[-1]] = name
    sha = hashlib.sha256()
    with open(path, 'wb') as out:
        written = [0]

        def put(data):
            out.write(data)
            sha.update(data)
            written[0] += len(data)

        records, pending, count = [], bytearray(), [0]

        def store(block):
            packed = compress(bytes(block))
            if len(packed) >= BLOCK:
                packed = bytes(block)
            if count[0] % PER_RECORD == 0:
                records.append([written[0]] + [0] * PER_RECORD)
            records[-1][1 + count[0] % PER_RECORD] = len(packed) - 1
            count[0] += 1
            put(packed)

        where, at = {}, 0
        for name in sorted(files):
            value = files[name]
            source = io.BytesIO(value) if isinstance(value, (bytes, bytearray)) else open(value, 'rb')
            size = 0
            with source:
                while True:
                    piece = source.read(BLOCK - len(pending))
                    if not piece:
                        break
                    pending += piece
                    size += len(piece)
                    if len(pending) == BLOCK:
                        store(pending)
                        pending = bytearray()
            where[name] = (at, size)
            at += size
        if pending or not count[0]:
            store(pending + bytes(BLOCK - len(pending)))
        data = (0, written[0])
        put(bytes(-written[0] % 8))
        rec = (written[0], len(records) * RECORD.size)
        for r in records:
            put(RECORD.pack(*r))
        names, name_at = bytearray(), {}
        queue, entries, nxt = [('', root)], [], 1
        while queue:   # breadth first, each folder's entries side by side, sorted without case
            name, node = queue.pop(0)
            if isinstance(node, dict):
                kids = sorted(node.items(), key=lambda kv: kv[0].lower())
                entries.append((name, node, nxt, len(kids)))
                nxt += len(kids)
                queue += kids
            else:
                entries.append((name, node, 0, 0))
        for name, _, _, _ in entries[1:]:
            if name not in name_at:
                raw = name.encode('utf-8')
                name_at[name] = len(names)
                names.extend([len(raw) & 0x7F | 0x80, len(raw) >> 7] if len(raw) >= 0x80 else [len(raw)])
                names.extend(raw)
        tree = bytearray()
        for i, (name, node, start, n) in enumerate(entries):
            offset = 0x7FFFFFFF if i == 0 else name_at[name]
            if isinstance(node, dict):
                tree += ENTRY.pack(offset, start, n, 0)
            else:
                a, size = where[node]
                tree += ENTRY.pack(offset | 0x80000000, a & 0xFFFFFFFF, size & 0xFFFFFFFF,
                                   ((size >> 16) & 0xFFFF0000) | ((a >> 32) & 0xFFFF))
        nm = (written[0], len(names))
        put(bytes(names))
        tr = (written[0], len(tree))
        put(bytes(tree))
        meta = (written[0], 0)
        total = written[0] + FOOTER.size
        sha.update(FOOTER.pack(*data, *rec, *nm, *tr, *meta, *meta, bytes(32), total, VERSION1, MAGIC))
        out.write(FOOTER.pack(*data, *rec, *nm, *tr, *meta, *meta, sha.digest(), total, VERSION1, MAGIC))


def pack(folder, path):
    """Packs a dumped game folder into a .zar (as Exzap's zarchive tool does)."""
    files = {}
    for top, _, names in os.walk(folder):
        for n in names:
            full = os.path.join(top, n)
            files[os.path.relpath(full, folder).replace(os.sep, '/')] = full
    write(path, files)
    return len(files)


def main():
    if len(sys.argv) == 4 and sys.argv[1] == '--pack':
        print('%s: %d files' % (sys.argv[3], pack(sys.argv[2], sys.argv[3])))
        return
    if len(sys.argv) < 2:
        sys.exit(__doc__.split('\n\n')[0] + '\n\nusage: zar.py ARCHIVE.zar [PATH]\n       zar.py --pack FOLDER OUT.zar')
    path = os.path.join(sys.argv[1], *sys.argv[2:3])
    for name in sorted(listdir(path), key=str.lower):
        full = os.path.join(path, name)
        print('%s/' % name if isdir(full) else '%-60s %d' % (name, getsize(full)))


if __name__ == '__main__':
    main()

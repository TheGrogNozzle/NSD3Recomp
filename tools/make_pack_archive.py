#!/usr/bin/env python3
"""Puts a data folder's files into one archive, <folder>/data.d3pack, for the game to read.

    python3 tools/make_pack_archive.py /path/to/pack            # writes /path/to/pack/data.d3pack
    python3 tools/make_pack_archive.py /path/to/pack --move     # the same, deleting each file once it is in
    python3 tools/make_pack_archive.py /path/to/pack --check    # compares the archive with the files
    python3 tools/make_pack_archive.py /path/to/pack --output /elsewhere/data.d3pack

The game opens tens of thousands of these files as it starts. Each new file is slow to open
on Windows (real-time virus scanning: about 1.5 ms a file, 90 s at a first start), while one
archive is opened once. With data.d3pack in the folder the game (src/host/pack.cpp) reads
every file the archive holds from it and anything else from the folder, so files added to
the folder later still count; to replace a file the archive holds, run this again. D3_PACK=0
makes the game ignore the archive.

Without --move the folder's files are left as they are, so the archive needs as much free
space again. --move deletes each file once the archive holds it safely (written, flushed to
disk and listed in an index saved on disk), so an existing pack becomes an archive with
little more space than the largest batch. A run that stops part-way leaves a readable archive
of what it moved and the rest still in the folder; run it again to finish. tools/ps4/ps4pack.py
--archive writes a new pack straight into an archive instead.

The text files at the top of the folder (index.txt, arenas.txt, ps4pack.txt ...) stay as
files: the game and the tools read them directly.

Format (little-endian): "D3PACK1\\0", u64 index offset, u64 index size, u32 file count,
u32 0; the files, each on a 16-byte boundary; then one index record a file: u64 offset,
u64 size, u16 path length, UTF-8 path relative to the folder with '/' between parts. Bytes
no index record covers (replaced files, older indexes) are skipped; --compact removes them.
"""
import argparse
import os
import shutil
import struct
import sys
import time

MAGIC = b"D3PACK1\0"
NAME = "data.d3pack"
ALIGN = 16
HEADER = struct.Struct("<8sQQII")
RECORD = struct.Struct("<QQH")
CHECKPOINT = 2 << 30            # --move saves an index (and deletes what it covers) every 2 GB


def stays_loose(rel):
    """Files kept out of the archive: the text files at the top of the folder, which the game
    (src/mods/loose_files.cpp: index.txt, arenas.txt) and the tools (ps4pack.txt) read directly."""
    return "/" not in rel and rel.lower().endswith(".txt")


def read_index(path):
    """{path: (offset, size)} of an archive, or None if the file is not one (or has no index
    yet: a run that stopped before saving its first one)."""
    try:
        with open(path, "rb") as f:
            head = f.read(HEADER.size)
            if len(head) < HEADER.size:
                return None
            magic, index_at, index_size, count, _ = HEADER.unpack(head)
            if magic != MAGIC or index_at < HEADER.size:
                return None
            f.seek(index_at)
            index = f.read(index_size)
    except OSError:
        return None
    entries, at = {}, 0
    for _ in range(count):
        if at + RECORD.size > len(index):
            return None
        offset, size, length = RECORD.unpack_from(index, at)
        at += RECORD.size
        entries[index[at:at + length].decode("utf-8")] = (offset, size)
        at += length
    return entries


class ArchiveWriter:
    """Writes an archive file by file. Opening an existing archive adds to it: new files go
    after everything already there, and a file added again replaces the earlier copy (whose
    bytes become dead space). commit() saves the index at the end and then points the header
    at it, each step flushed to disk, so a run that stops at any moment leaves the archive as
    of the last commit. Paths are matched ignoring case, as the game matches them."""

    def __init__(self, path):
        self.path = path
        existing = read_index(path) if os.path.exists(path) else None
        self.entries = {}       # path -> (offset, size)
        self.by_key = {}        # path in lower case -> path
        if existing is None:
            self.f = open(path, "w+b")
            self.f.write(HEADER.pack(MAGIC, 0, 0, 0, 0))   # no index yet: the game ignores it
        else:
            self.f = open(path, "r+b")
            for rel, e in existing.items():
                self.entries[rel] = e
                self.by_key[rel.lower()] = rel
        self.f.seek(0, os.SEEK_END)
        self.live = sum(size for _, size in self.entries.values())
        self.since_commit = 0

    def has(self, rel):
        return rel.lower() in self.by_key

    def remove(self, rel):
        old = self.by_key.pop(rel.lower(), None)
        if old is not None:
            self.live -= self.entries.pop(old)[1]

    def _start(self, rel):
        if len(rel.encode("utf-8")) > 0xFFFF:
            raise ValueError(f"path too long: {rel}")
        self.remove(rel)
        at = self.f.seek(0, os.SEEK_END)
        pad = -at % ALIGN
        if pad:
            self.f.write(b"\0" * pad)
        return at + pad

    def _finish(self, rel, at, size):
        self.entries[rel] = (at, size)
        self.by_key[rel.lower()] = rel
        self.live += size
        self.since_commit += size

    def same(self, rel, data):
        """Whether the archive already holds exactly these bytes under this path."""
        old = self.by_key.get(rel.lower())
        if old is None or self.entries[old][1] != len(data):
            return False
        offset, size = self.entries[old]
        self.f.seek(offset)
        equal = self.f.read(size) == data
        self.f.seek(0, os.SEEK_END)
        return equal

    def add(self, rel, data):
        """Adds a file; one already held with the same bytes is left where it is, so running
        a conversion again does not write the archive a second time."""
        if self.same(rel, data):
            return
        at = self._start(rel)
        self.f.write(data)
        self._finish(rel, at, len(data))

    def add_file(self, rel, source):
        at = self._start(rel)
        size = 0
        with open(source, "rb") as f:
            while chunk := f.read(1 << 20):
                self.f.write(chunk)
                size += len(chunk)
        self._finish(rel, at, size)

    def commit(self):
        records = []
        for rel, (offset, size) in sorted(self.entries.items()):
            path = rel.encode("utf-8")
            records.append(RECORD.pack(offset, size, len(path)) + path)
        index = b"".join(records)
        index_at = self.f.seek(0, os.SEEK_END)
        self.f.write(index)
        self.f.flush()
        os.fsync(self.f.fileno())
        self.f.seek(0)
        self.f.write(HEADER.pack(MAGIC, index_at, len(index), len(records), 0))
        self.f.flush()
        os.fsync(self.f.fileno())
        self.f.seek(0, os.SEEK_END)
        self.since_commit = 0

    def dead(self):
        """Bytes not in any file: replaced copies, older indexes, padding."""
        return self.f.seek(0, os.SEEK_END) - HEADER.size - self.live

    def close(self):
        self.commit()
        self.f.close()

    def compact(self):
        """Rewrites the archive without its dead space (needs room for the live files again)."""
        self.commit()
        part = self.path + ".part"
        out = ArchiveWriter.__new__(ArchiveWriter)
        out.path, out.entries, out.by_key, out.live, out.since_commit = part, {}, {}, 0, 0
        out.f = open(part, "w+b")
        out.f.write(HEADER.pack(MAGIC, 0, 0, 0, 0))
        for rel, (offset, size) in sorted(self.entries.items(), key=lambda kv: kv[1][0]):
            at = out._start(rel)
            self.f.seek(offset)
            left = size
            while left:
                chunk = self.f.read(min(left, 1 << 20))
                if not chunk:
                    raise IOError(f"{self.path} ends inside {rel}")
                out.f.write(chunk)
                left -= len(chunk)
            out._finish(rel, at, size)
        out.close()
        self.f.close()
        os.replace(part, self.path)
        self.__init__(self.path)


def compact_if_wasteful(writer, say=print):
    """Compacts when dead space passes 1 GB and a tenth of the archive."""
    dead = writer.dead()
    if dead > (1 << 30) and dead > writer.live // 10:
        free = shutil.disk_usage(os.path.dirname(os.path.abspath(writer.path))).free
        if free < writer.live + (1 << 30):
            say(f"{writer.path} has {dead / 1e9:.1f} GB of replaced copies; taking them out needs "
                f"{writer.live / 1e9:.0f} GB free for a moment, and the drive has {free / 1e9:.0f} GB: left as it is")
            return
        say(f"compacting {writer.path}: {dead / 1e9:.1f} GB of replaced copies")
        writer.compact()


def files_in(folder, skip=()):
    """Every file under the folder, as (relative path with '/', full path), in a fixed order.
    Hidden files, the archive and the files in `skip` (full paths) are left out."""
    skip = {os.path.abspath(s) for s in skip}
    out = []
    for root, dirs, names in os.walk(folder, followlinks=True):
        dirs[:] = sorted(d for d in dirs if not d.startswith("."))
        for name in sorted(names):
            if name.startswith(".") or name in (NAME, NAME + ".part"):
                continue
            full = os.path.join(root, name)
            if os.path.abspath(full) in skip:
                continue
            rel = os.path.relpath(full, folder).replace(os.sep, "/")
            if os.path.isfile(full):
                out.append((rel, full))
    return out


def case_clashes(files):
    seen = {}
    for rel, _ in files:
        low = rel.lower()
        if low in seen:
            sys.exit(f"two files differ only in case, which the game cannot tell apart: {seen[low]} and {rel}")
        seen[low] = rel


def remove_empty_folders(folder):
    for root, dirs, names in os.walk(folder, topdown=False):
        if root != folder and not os.listdir(root):
            os.rmdir(root)


def build(folder, output, move=False):
    files = [(rel, full) for rel, full in files_in(folder, skip=[output, output + ".part"]) if not stays_loose(rel)]
    case_clashes(files)
    began = time.time()
    if move:
        writer = ArchiveWriter(output)          # adds to an archive a stopped run left
    else:
        part = output + ".part"
        if os.path.exists(part):
            os.remove(part)
        writer = ArchiveWriter(part)
    pending = []                                # moved into the archive, not yet deleted
    total = 0
    for i, (rel, full) in enumerate(files):
        writer.add_file(rel, full)
        total += writer.entries[rel][1]
        if move:
            pending.append(full)
            if writer.since_commit >= CHECKPOINT:
                writer.commit()
                for p in pending:
                    os.remove(p)
                pending = []
        if (i + 1) % 10000 == 0:
            print(f"  {i + 1} of {len(files)} files, {total / 1e9:.1f} GB", flush=True)
    writer.close()
    for p in pending:
        os.remove(p)
    if move:
        remove_empty_folders(folder)
    else:
        os.replace(part, output)
    print(f"{len(files)} files, {total / 1e9:.2f} GB, {'moved ' if move else ''}into {output} "
          f"({time.time() - began:.0f} s)")
    if move:
        writer = ArchiveWriter(output)
        compact_if_wasteful(writer)
        writer.f.close()


def check(folder, path):
    entries = read_index(path)
    if entries is None:
        sys.exit(f"{path} is not an archive (or has no index)")
    files = {rel: full for rel, full in files_in(folder, skip=[path]) if not stays_loose(rel)}
    missing = sorted(set(files) - set(entries))
    archived_only = sorted(set(entries) - set(files))
    bad = 0
    with open(path, "rb") as pack:
        for rel, (offset, size) in entries.items():
            if rel not in files:
                continue
            pack.seek(offset)
            with open(files[rel], "rb") as f:
                if os.fstat(f.fileno()).st_size != size or f.read() != pack.read(size):
                    bad += 1
                    print(f"differs: {rel}")
    print(f"{len(entries)} files in the archive; {len(missing)} only in the folder, {len(archived_only)} only in the "
          f"archive{' (as after --move)' if archived_only else ''}, {bad} different")
    for rel in missing[:20]:
        print(f"only in the folder: {rel}")
    return 0 if not bad else 1


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("folder", help="the data folder (D3_SNO_DIR)")
    p.add_argument("--move", action="store_true",
                   help="delete each file once the archive holds it (needs little free space); adds to an existing "
                        "archive")
    p.add_argument("--check", action="store_true", help="compare the existing archive with the folder's files")
    p.add_argument("--compact", action="store_true", help="rewrite the archive without its dead space")
    p.add_argument("--output", help="where to write the archive (default <folder>/data.d3pack); the game looks for it "
                                    "as data.d3pack in the folder D3_SNO_DIR names")
    a = p.parse_args()
    if not os.path.isdir(a.folder):
        sys.exit(f"not a folder: {a.folder}")
    output = a.output or os.path.join(a.folder, NAME)
    if a.check:
        sys.exit(check(a.folder, output))
    if a.compact:
        writer = ArchiveWriter(output)
        writer.compact()
        writer.f.close()
        print(f"{output}: compacted")
        return
    build(a.folder, output, move=a.move)


if __name__ == "__main__":
    main()

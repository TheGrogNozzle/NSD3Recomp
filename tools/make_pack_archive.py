#!/usr/bin/env python3
"""Puts a data folder's files into one archive, <folder>/data.d3pack, for the game to read.

    python3 tools/make_pack_archive.py /path/to/pack            # writes /path/to/pack/data.d3pack
    python3 tools/make_pack_archive.py /path/to/pack --check    # compares the archive with the files
    python3 tools/make_pack_archive.py /path/to/pack --output /elsewhere/data.d3pack

The game opens tens of thousands of these files as it starts. Each new file is slow to open
on Windows (real-time virus scanning: about 1.5 ms a file, 90 s at a first start), while one
archive is opened once. With data.d3pack in the folder the game (src/host/pack.cpp) reads
every file the archive holds from it and anything else from the folder, so files added to
the folder later still count. The folder's own files are left as they are; the archive needs
as much free space again. D3_PACK=0 makes the game ignore the archive.

Format (little-endian): "D3PACK1\\0", u64 index offset, u64 index size, u32 file count,
u32 0; the files, each on a 16-byte boundary; then one index record a file: u64 offset,
u64 size, u16 path length, UTF-8 path relative to the folder with '/' between parts.
"""
import argparse
import os
import struct
import sys
import time

MAGIC = b"D3PACK1\0"
NAME = "data.d3pack"
ALIGN = 16
HEADER = struct.Struct("<8sQQII")
RECORD = struct.Struct("<QQH")


def files_in(folder):
    """Every file under the folder, as (relative path with '/', full path), in a fixed order.
    Hidden files and the archive itself are left out."""
    out = []
    for root, dirs, names in os.walk(folder, followlinks=True):
        dirs[:] = sorted(d for d in dirs if not d.startswith("."))
        for name in sorted(names):
            if name.startswith(".") or name in (NAME, NAME + ".part"):
                continue
            full = os.path.join(root, name)
            rel = os.path.relpath(full, folder).replace(os.sep, "/")
            if os.path.isfile(full):
                out.append((rel, full))
    return out


def build(folder, output):
    files = files_in(folder)
    keys = {}
    for rel, _ in files:
        low = rel.lower()
        if low in keys:
            sys.exit(f"two files differ only in case, which the game cannot tell apart: {keys[low]} and {rel}")
        keys[low] = rel
    part = output + ".part"
    records = []
    began = time.time()
    total = 0
    with open(part, "wb") as out:
        out.write(b"\0" * HEADER.size)
        for i, (rel, full) in enumerate(files):
            at = out.tell()
            pad = -at % ALIGN
            if pad:
                out.write(b"\0" * pad)
                at += pad
            size = 0
            with open(full, "rb") as f:
                while chunk := f.read(1 << 20):
                    out.write(chunk)
                    size += len(chunk)
            path = rel.encode("utf-8")
            if len(path) > 0xFFFF:
                sys.exit(f"path too long: {rel}")
            records.append(RECORD.pack(at, size, len(path)) + path)
            total += size
            if (i + 1) % 10000 == 0:
                print(f"  {i + 1} of {len(files)} files, {total / 1e9:.1f} GB", flush=True)
        index_at = out.tell()
        index = b"".join(records)
        out.write(index)
        out.seek(0)
        out.write(HEADER.pack(MAGIC, index_at, len(index), len(records), 0))
    os.replace(part, output)
    print(f"{len(records)} files, {total / 1e9:.2f} GB, in {output} ({time.time() - began:.0f} s)")


def read_index(path):
    with open(path, "rb") as f:
        magic, index_at, index_size, count, _ = HEADER.unpack(f.read(HEADER.size))
        if magic != MAGIC:
            sys.exit(f"{path} is not an archive")
        f.seek(index_at)
        index = f.read(index_size)
    entries, at = {}, 0
    for _ in range(count):
        offset, size, length = RECORD.unpack_from(index, at)
        at += RECORD.size
        entries[index[at:at + length].decode("utf-8")] = (offset, size)
        at += length
    return entries


def check(folder, path):
    entries = read_index(path)
    files = dict(files_in(folder))
    missing = sorted(set(files) - set(entries))
    extra = sorted(set(entries) - set(files))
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
    print(f"{len(entries)} files in the archive; {len(missing)} only in the folder, {len(extra)} only in the archive, "
          f"{bad} different")
    for rel in missing[:20]:
        print(f"only in the folder: {rel}")
    return 0 if not bad else 1


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("folder", help="the data folder (D3_SNO_DIR)")
    p.add_argument("--check", action="store_true", help="compare the existing archive with the folder's files")
    p.add_argument("--output", help="where to write the archive (default <folder>/data.d3pack); the game looks for it "
                                    "as data.d3pack in the folder D3_SNO_DIR names")
    a = p.parse_args()
    if not os.path.isdir(a.folder):
        sys.exit(f"not a folder: {a.folder}")
    output = a.output or os.path.join(a.folder, NAME)
    if a.check:
        sys.exit(check(a.folder, output))
    build(a.folder, output)


if __name__ == "__main__":
    main()

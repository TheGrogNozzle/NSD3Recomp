#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stage selected metadata from already accessible, unencrypted PS4 CPKs."""
import argparse
from contextlib import closing
from pathlib import Path
import re
import struct
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parent / "port10"))
from cpk import CPK


class ProtectedSector(ValueError):
    pass


class PlainCPK(CPK):
    """The CPK layout is shared; refuse protected sectors rather than decoding them."""

    def comp_sector(self, index):
        if index in self.cache:
            return self.cache[index]
        self.f.seek(self.hsize + index * self.css)
        raw = self.f.read(self.css * 6)
        start = self.c2off(index)
        end = self.dsize if index == self.ncomp - 1 else self.c2off(index + 1)
        out = bytearray()
        cursor = 0
        while len(out) < end - start:
            if cursor + 6 > len(raw):
                raise ValueError("truncated CPK sector")
            low, high, size = struct.unpack_from("<HHH", raw, cursor)
            cursor += 6
            if size & 0x8000:
                raise ProtectedSector("protected CPK sector; supply accessible metadata instead")
            if not size or cursor + size > len(raw):
                raise ValueError("invalid CPK chunk length")
            expected = low | (high << 16)
            if not expected or expected > end - start - len(out):
                raise ValueError("invalid CPK chunk output length")
            value = zlib.decompressobj().decompress(raw[cursor:cursor + size], expected + 1)
            if len(value) != expected:
                raise ValueError("CPK chunk decompressed to an unexpected length")
            out += value
            cursor += size
        if len(out) != end - start:
            raise ValueError("CPK sector decompressed to an unexpected length")
        if len(self.cache) > 64:
            self.cache.clear()
        self.cache[index] = bytes(out)
        return self.cache[index]


def archives(folders):
    base, updates = {}, {}
    for folder in folders:
        if not (folder / "CPKs").is_dir():
            raise ValueError(f"expected a CPKs directory in {folder}")
        for path in sorted((folder / "CPKs").glob("*.cpk")):
            if path.stem in {"CoreCommon", "CoreData", "Common", "Data", "ClientCommon", "ServerCommon",
                              "Act1", "Act2", "Act3", "Act4", "Act5"}:
                base[path.name] = path
        for path in sorted((folder / "Update" / "CPKs").glob("Patch*.cpk")):
            match = re.fullmatch(r"Patch(\d+)_(\d+)_(\d+)([a-z]?)\.cpk", path.name)
            if match:
                key = (*map(int, match.groups()[:3]), match[4])
                updates[key] = path
    return [*(base[k] for k in sorted(base)), *(updates[k] for k in sorted(updates))]


def canonical_name(name):
    name = name.replace("\\", "/").lower()
    if any(part in {"", ".", ".."} for part in name.split("/")) or ":" in name:
        return None
    return name


def wanted(name):
    if not name:
        return None
    if name in {"coretoc.dat", "ui/gamehudpc.ui"} or re.fullmatch(r"gamebalance/[^/]+\.gam", name):
        return name
    if name.endswith(".achu") and re.fullmatch(r"(?:achievement/)?[a-z0-9_.-]+", name):
        return name
    return None


def locale_archives(folders, locale):
    if not re.fullmatch(r"[a-z]{2}[A-Z]{2}", locale):
        raise ValueError("locale must look like enUS")
    base, updates = {}, {}
    for folder in folders:
        for directory, paths in ((folder / "CPKs", base), (folder / "Update" / "CPKs", updates)):
            for path in directory.glob(locale + "_*.cpk"):
                paths[path.name] = path
    return [*(base[k] for k in sorted(base)), *(updates[k] for k in sorted(updates))]


def select(folders, locale="enUS"):
    result, catalog = {}, set()
    for path, stage_payloads in [
        *((path, True) for path in archives(folders)),
        *((path, False) for path in locale_archives(folders, locale)),
    ]:
        archive = PlainCPK(path)
        with closing(archive.f):
            for i, name in enumerate(archive.names):
                name = canonical_name(name)
                if name:
                    catalog.add(name)
                if stage_payloads:
                    target = wanted(name)
                    if target:
                        result[target] = path, i
    return result, catalog


def stage(folders, output, allow_missing_coretoc=False, locale="enUS"):
    files, catalog = select(folders, locale)
    required = {"ui/gamehudpc.ui"} if allow_missing_coretoc else {"coretoc.dat", "ui/gamehudpc.ui"}
    missing = required - files.keys()
    if missing:
        raise ValueError("PS4 metadata not found: " + ", ".join(sorted(missing)))
    output.mkdir(parents=True, exist_ok=True)
    if any(output.iterdir()):
        raise ValueError("metadata destination must be empty")
    count, skipped = 0, []
    for name, (path, index) in sorted(files.items()):
        archive = PlainCPK(path)
        try:
            with closing(archive.f):
                data = archive.get(index)
        except ProtectedSector:
            if name == "ui/gamehudpc.ui" or (name == "coretoc.dat" and not allow_missing_coretoc):
                raise
            skipped.append(name)
            continue
        target = output / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        count += 1
    (output / "archive-catalog.txt").write_text("\n".join(sorted(catalog)) + "\n")
    return count, skipped


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ps4", required=True, type=Path, action="append",
                        help="already accessible PS4 game folder holding CPKs; base first when repeated")
    parser.add_argument("--out", required=True, type=Path, help="empty private scratch directory")
    parser.add_argument("--allow-missing-coretoc", action="store_true",
                        help="stage available metadata and a names-only archive catalog for preview")
    parser.add_argument("--locale", default="enUS", help="locale archive names to include in preview catalog")
    args = parser.parse_args()
    try:
        count, skipped = stage(args.ps4, args.out, args.allow_missing_coretoc, args.locale)
    except (OSError, AssertionError, ValueError, struct.error, zlib.error) as error:
        parser.exit(1, f"PS4 metadata staging failed: {error}\n")
    print(f"Staged {count} private metadata files.")
    for name in skipped:
        print(f"Not staged (protected): {name}", file=sys.stderr)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stage selected metadata from local PS4 CPKs."""
import argparse
import fnmatch
import hashlib
from contextlib import closing
from pathlib import Path
import re
import struct
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parent / "port10"))
sys.path.insert(0, str(Path(__file__).resolve().parent / "ps4"))
from cpk import CPK, decxor
import zar


class MetadataCPK(CPK):
    """Read the game's CPK packet format with checked decompressed lengths."""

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
            low, high, size_word = struct.unpack_from("<HHH", raw, cursor)
            cursor += 6
            size = size_word & 0x7fff
            if not size or cursor + size > len(raw):
                raise ValueError("invalid CPK chunk length")
            expected = low | (high << 16)
            if not expected or expected > end - start - len(out):
                raise ValueError("invalid CPK chunk output length")
            payload = raw[cursor:cursor + size]
            if size_word & 0x8000:
                payload = decxor(payload)
            value = zlib.decompressobj().decompress(payload, expected + 1)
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


def files(directory, pattern):
    """directory.glob(pattern), for a folder inside a .zar too (tools/ps4/zar.py)."""
    try:
        names = zar.listdir(directory)
    except OSError:
        return []
    return [directory / n for n in sorted(names) if fnmatch.fnmatch(n, pattern) and zar.isfile(directory / n)]


def archives(folders):
    base, updates = {}, {}
    for folder in folders:
        if not zar.isdir(folder / "CPKs"):
            raise ValueError(f"expected a CPKs directory in {folder}")
        for path in files(folder / "CPKs", "*.cpk"):
            if path.stem in {"CoreCommon", "CoreData", "Common", "Data", "ClientCommon", "ServerCommon",
                              "Act1", "Act2", "Act3", "Act4", "Act5"}:
                base[path.name] = path
        for path in files(folder / "Update" / "CPKs", "Patch*.cpk"):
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
            for path in files(directory, locale + "_*.cpk"):
                paths[path.name] = path
    return [*(base[k] for k in sorted(base)), *(updates[k] for k in sorted(updates))]


def game_locale(folders):
    """The language the game runs in with this copy: enUS, else enGB (a European CUSA00433 copy has
    no enUS archives), else ptBR (a Brazilian CUSA00243 copy with no English ones), else ruRU (the
    Polish and Russian CUSA00434), as
    tools/ps4/ps4pack.py game_locale."""
    for locale in ("enUS", "enGB", "ptBR", "ruRU"):
        if locale_archives(folders, locale):
            return locale
    return "enUS"


def select(folders, locale=None):
    locale = locale or game_locale(folders)
    result, catalog = {}, set()
    for path, stage_payloads in [
        *((path, True) for path in archives(folders)),
        *((path, False) for path in locale_archives(folders, locale)),
    ]:
        archive = MetadataCPK(path)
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


# The game's 40-entry text colour table (FONTCOLOR_ order, RGBA bytes), found in the player's
# own 2.7.7 eboot.bin by its SHA-256 (the same in NSDiablo3Decomp's desktop_small_tables.py,
# which reads the staged copy). Only the hash is kept in the repository. Without it the
# decomp falls back to a made-up palette, which washed out item text (issue 245).
FONT_COLORS_SHA256 = "0db7c202285fd1af5be1b2149bdeb2feefc69b1fa4f7170dd01e76c640805d45"
FONT_COLORS_SIZE = 160
FONT_COLORS_FILE = "font-colors.bin"


def find_font_colors(data):
    """The colour table in an executable's bytes, or None. Every entry's alpha is 0xff, so only
    windows of 40 such entries are hashed."""
    for start in range(4):
        alphas = data[start + 3::4]
        for run in re.finditer(rb"\xff{40,}", alphas):
            for entry in range(run.start(), run.end() - 39):
                at = start + entry * 4
                window = data[at:at + FONT_COLORS_SIZE]
                if hashlib.sha256(window).hexdigest() == FONT_COLORS_SHA256:
                    return window
    return None


# The game's error sound table: the actor tag of the line the hero says for each GAMEERROR_
# (196 little-endian words, 0xffffffff for none), found and kept the same way (the hash is the
# one in desktop_small_tables.py). The hand-made fallback left many errors silent (issue 252).
ERROR_SOUNDS_SHA256 = "a224e86a2059a2a5d74d77577c3c9103d8e7e90d2dd1bce7d0ac8f8c8af9e932"
ERROR_SOUNDS_COUNT = 196
ERROR_SOUNDS_FILE = "error-sounds.bin"
# A word of the table: none (0xffffffff) or a non-zero tag below 2^20.
_SOUND_WORD = rb"(?:\xff\xff\xff\xff|(?!\x00\x00\x00\x00)[\x00-\xff][\x00-\xff][\x00-\x0f]\x00)"
_SOUND_TABLE = re.compile(rb"(?=(?:" + _SOUND_WORD + rb"){%d})" % ERROR_SOUNDS_COUNT, re.S)


def find_error_sounds(data):
    """The error sound table in an executable's bytes, or None: windows whose every word could
    be an entry are hashed."""
    size = ERROR_SOUNDS_COUNT * 4
    for match in _SOUND_TABLE.finditer(data):
        window = data[match.start():match.start() + size]
        if hashlib.sha256(window).hexdigest() == ERROR_SOUNDS_SHA256:
            return window
    return None


# The game's table of effects drawn on actors in a given state (RActors.cpp
# cgarAppearanceAttribParticles: 51 rows of attribute, parameter, global SNO, effect tag),
# found and kept the same way. The hand-made fallback misses 7 of the console's effects.
ACTOR_PARTICLES_SHA256 = "16e0aa39b752c183398562e7f8ecf03f46f9592b4d79c2f5ab5b34c9f8044410"
ACTOR_PARTICLES_ROWS = 51
ACTOR_PARTICLES_FILE = "actor-particles.bin"
# A row: a non-zero attribute below 2^16, a parameter and a global SNO that are each -1 or
# below 2^16, and an effect tag that is none or below 2^24.
_SMALL = rb"(?:\xff\xff\xff\xff|[\x00-\xff][\x00-\xff]\x00\x00)"
_PARTICLE_ROW = (rb"(?!\x00\x00)[\x00-\xff][\x00-\xff]\x00\x00" + _SMALL + _SMALL +
                 rb"(?:\xff\xff\xff\xff|[\x00-\xff][\x00-\xff][\x00-\xff]\x00)")
_PARTICLE_TABLE = re.compile(rb"(?=(?:" + _PARTICLE_ROW + rb"){%d})" % ACTOR_PARTICLES_ROWS, re.S)


def find_actor_particles(data):
    """The actor particle table in an executable's bytes, or None."""
    size = ACTOR_PARTICLES_ROWS * 16
    for match in _PARTICLE_TABLE.finditer(data):
        window = data[match.start():match.start() + size]
        if hashlib.sha256(window).hexdigest() == ACTOR_PARTICLES_SHA256:
            return window
    return None


def eboot_table(folders, find):
    """A table from the copy's eboot.bin: the update's first (the base game's 1.0x executable
    has none), then an update inside the game folder, then each folder's own (a merged copy)."""
    for folder in [*reversed(folders)]:
        for path in (folder / "eboot.bin", folder / "Update" / "eboot.bin"):
            if not zar.isfile(path):
                continue
            with closing(zar.open_file(path)) as f:
                table = find(f.read())
            if table:
                return table, path
    return None, None


def font_colors(folders):
    return eboot_table(folders, find_font_colors)


def error_sounds(folders):
    return eboot_table(folders, find_error_sounds)


def actor_particles(folders):
    return eboot_table(folders, find_actor_particles)


def stage(folders, output, allow_missing_coretoc=False, locale=None):
    files, catalog = select(folders, locale)
    required = {"ui/gamehudpc.ui"} if allow_missing_coretoc else {"coretoc.dat", "ui/gamehudpc.ui"}
    missing = required - files.keys()
    if missing:
        raise ValueError("PS4 metadata not found: " + ", ".join(sorted(missing)))
    output.mkdir(parents=True, exist_ok=True)
    if any(output.iterdir()):
        raise ValueError("metadata destination must be empty")
    for name, (path, index) in sorted(files.items()):
        archive = MetadataCPK(path)
        with closing(archive.f):
            data = archive.get(index)
            if len(data) != archive.info(index)[1]:
                raise ValueError(f"truncated metadata file: {name}")
        target = output / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    (output / "archive-catalog.txt").write_text("\n".join(sorted(catalog)) + "\n")
    count = len(files)
    for what, find, file, fallback in (
            ("Text colours", font_colors, FONT_COLORS_FILE, "item names use stand-in colours"),
            ("Error voice lines", error_sounds, ERROR_SOUNDS_FILE, "the hero stays silent for some errors"),
            ("Actor effects", actor_particles, ACTOR_PARTICLES_FILE, "some monster effects are stand-ins")):
        table, source = find(folders)
        if table:
            (output / file).write_bytes(table)
            print(f"{what}: the game's own, from {source.name} in {source.parent.name}.")
            count += 1
        else:
            print(f"{what}: not found in the copy's eboot.bin (the 2.7.7 update's); {fallback}.")
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ps4", required=True, type=Path, action="append",
                        help="already accessible PS4 game folder holding CPKs; base first when repeated")
    parser.add_argument("--out", required=True, type=Path, help="empty private scratch directory")
    parser.add_argument("--allow-missing-coretoc", action="store_true",
                        help="stage available metadata and a names-only archive catalog for preview")
    parser.add_argument("--locale", help="locale archive names to include in preview catalog (default enUS, "
                        "else enGB for a European copy, else ptBR for a Brazilian one with no English, else ruRU)")
    args = parser.parse_args()
    try:
        count = stage(args.ps4, args.out, args.allow_missing_coretoc, args.locale)
    except (OSError, AssertionError, ValueError, struct.error, zlib.error) as error:
        parser.exit(1, f"PS4 metadata staging failed: {error}\n")
    print(f"Staged {count} private metadata files.")


if __name__ == "__main__":
    main()

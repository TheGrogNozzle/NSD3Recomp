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


# The console's own message and save formats (issue: PS4-only builds used renumbered desktop
# schemas, so their saves and network messages were their own). The 2.7.7 eboot.bin carries the
# same 24 protobuf FileDescriptorProtos and the four saved-attribute tables as the Switch's
# main.elf; they are found by SHA-256 (the pins in NSDiablo3Decomp's
# tools/desktop_console_formats.py, which checks them again) and staged in console-formats/.
CONSOLE_FORMATS_DIR = "console-formats"
CONSOLE_DESCRIPTORS = {
    "Account": (5933, "44283afbbee94a41cd6743c3508f466bab0150318e8447b3e15c5828bf801d75"),
    "AccountMigration": (4621, "3819150e118b2dd92b4d1cd7427318a5aaa7808932510b90f50da976eaee9684"),
    "Achievements": (863, "b09a5f72cdb62cc92dd1d6a6b74c3bb6a80ed1c425ea45c991a6a322c813779a"),
    "AchievementsStaticData": (1574, "b4a2b51db7c804bcb4adbaba0f5fb8bce18efcb1dde519822a10399f757b1b51"),
    "AttributeSerializer": (238, "ff7582e4bb95dc5c5f0a2b23fa752b8c8f1b8d31754fe87d85787ba49e338d5d"),
    "CS": (2517, "595ad46389bb728437a32c5bc000ec41e3d7f7f84e5496194cdfc10d509d69e8"),
    "ChallengeRifts": (435, "6fce2f6af12b77b57dc0bc7d4afd9e9d967499751859e2e9d18f9a44f4ca995f"),
    "Console": (1283, "1b19c3c7ec432367c1c6400a1417a4ad0f39aa2363c217c09de4b354733a0484"),
    "ConsoleMail": (669, "acd183a3475c8c6bf3e51d3cab4b868446b610b2851de7aeb6f26d079794487d"),
    "CosmeticItems": (271, "e4707e60c046b3cc7182d69aad6d6a3497ff270993b14aba48e65c3404e204b2"),
    "GameBalance": (189, "d0d69539adc434c7e21c1892b48638071cc1186a6bfe542dbbf733ec505a3ab7"),
    "GameMessage": (13047, "f3010b78b68e8cfa85805c34c5b548bb92f0d4cf89e3e041538d7986bcc227a0"),
    "Guild": (3409, "81c840167221cc6a4b926d31eb777358cf7e9b96ebb485f714d1b91bcd3dd2c2"),
    "Hero": (3066, "5c1970bb363e80756eb9847ffca4ff3233ba39eb86a37eac9927fc58c6b8ff16"),
    "HeroCommon": (1841, "d5562cf6e45443f3b46f09329351600cef383777c9472b5a5a97880f6ce53183"),
    "Hireling": (320, "f9ff3110e17a232b931d4230a4f120af44357f99d9290e6df4494c7ec97b5ae7"),
    "ItemCrafting": (557, "f37dcf7054fa871534410ade8c21d6b6030c6438efd413af0e5c90e0916a7c01"),
    "Items": (2628, "6457ca14d74228b2d82f2a0b9e82610458d593297baa12d51011b89744d08c61"),
    "Leaderboard": (3373, "1bf0931f380e38b61e98760217667e7972585d36be2a46ed3ec3c13814d22857"),
    "OnlineService": (1803, "b1386e5977878bd5a9193a873cb313adf9c2cb2ac38f5a3f1768a8f44254816f"),
    "PartyMessage": (754, "fff62d638243bda58ad80c1b25f5da0ed389a5b1c763cb7827dba1e00a58c5eb"),
    "Profile": (3781, "3234fe8aae66b84756ba08d4940c21c12a78a31feaf76ba30a56d88298017434"),
    "Quest": (497, "8dd921f6da4ffbfe9c9c488d55c301e543c2fc948ed0cdba80128bbe1ee61070"),
    "Settings": (7852, "e3bbbae2d259f54990b6153492c5b395df816947a9a688de7385ac71ade194f2"),
}
CONSOLE_ATTRIBUTE_TABLES = {
    "account_attribs": (23, "7de26e1ed87a973aec5b8a7e7ecf3daeb48ad0f6146cb6c9d336a1fb70ff270c"),
    "account_wide_attribs": (10, "623841f1d1fc66bbdb49612796d980744445b0eea7c6632f8b645be518c834b5"),
    "partition_attribs": (13, "1499a16678d6586de2a18f6a03e897ca2a58355767b8ae5d3f7ac16f69139651"),
    "hero_attribs": (27, "45ada685b591d664bf0a7310492232072aaf76d3a5b6f6b3f6bfde730f5b3a30"),
}
# A saved-attribute row: a saved id below 2^12 and an attribute below 2^16.
_ATTRIB_ROW = rb"[\x00-\xff][\x00-\x0f]\x00\x00[\x00-\xff][\x00-\xff]\x00\x00"


def find_console_formats(data):
    """{relative path: bytes} of every pinned descriptor and table in an executable's bytes, or
    None unless all of them are there (a partial set would mix two formats)."""
    found = {}
    for name, (size, sha) in CONSOLE_DESCRIPTORS.items():
        file = f"{name}.proto".encode()
        anchor = b"\x0a" + bytes([len(file)]) + file
        for match in re.finditer(re.escape(anchor), data):
            window = data[match.start():match.start() + size]
            if hashlib.sha256(window).hexdigest() == sha:
                found[f"{CONSOLE_FORMATS_DIR}/{name}.desc"] = window
                break
        else:
            return None
    for name, (rows, sha) in CONSOLE_ATTRIBUTE_TABLES.items():
        table = re.compile(rb"(?=(?:" + _ATTRIB_ROW + rb"){%d})" % rows, re.S)
        for match in table.finditer(data):
            window = data[match.start():match.start() + rows * 8]
            if match.start() % 4 == 0 and hashlib.sha256(window).hexdigest() == sha:
                found[f"{CONSOLE_FORMATS_DIR}/{name}.bin"] = window
                break
        else:
            return None
    return found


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


def console_formats(folders):
    return eboot_table(folders, find_console_formats)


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
    formats, source = console_formats(folders)
    if formats:
        for name, data in sorted(formats.items()):
            target = output / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        print(f"Save and message formats: the game's own, from {source.name} in {source.parent.name}.")
        count += len(formats)
    else:
        print("Save and message formats: not found in the copy's eboot.bin (the 2.7.7 update's); "
              "saves use the desktop v1 format and LAN play only reaches other PS4-only copies.")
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

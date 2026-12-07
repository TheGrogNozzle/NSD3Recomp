# SPDX-License-Identifier: GPL-3.0-or-later
"""nup.py: reads a .nup, the container a player can keep their own Switch dump in, and unpacks
the game from it into a folder (exefs/ and romfs/) that the setup reads like an extracted copy.

A .nup (https://github.com/a55uka/nup, SPEC.md, format version 1) holds files that are already
plain: the player's own tools extracted them from their dump before packing. Nothing here
decrypts, and no keys are read or asked for. It is a header, a table of contents listing each
package (the base game, its updates, DLC) as a tree of folders and files, then the files' bytes,
each stored as is or as one zstd frame. Files with the same contents may share their bytes.

The game is the base package with each update laid over it in version order, path by path, as
the console applies an update (SPEC.md: "consumer overlays the `update` package tree onto
`base`"). Of the add-on content (DLC), only the language packs are read (issue 122): Japanese,
Chinese, Korean and the other languages the console adds as a pack each. Their archives
(jpJP_Common.cpk and the rest, at the top of the pack's RomFS) are unpacked into
language-packs/<pack's title ID>/, where the setup finds them (tools/ps4/ps4game.py).

    python3 tools/nup.py info game.nup
    python3 tools/nup.py unpack game.nup out/

zstd needs Python 3.14 (compression.zstd; the release brings it) or the zstandard package.
"""
import hashlib
import os
import re
import shutil
import struct
import sys

MAGIC = b"NUP\x01"
TOC_MAGIC = b"TOC\x01"
NO_DIR = 0xFFFFFFFF
KINDS = ("base", "update", "addon", "addon_update", "system")
BASE, UPDATE, ADDON, ADDON_UPDATE = 0, 1, 2, 3
LANGUAGE_CPK = re.compile(r"^[a-z]{2}[A-Z]{2}_.+\.cpk$", re.IGNORECASE)   # as tools/ps4/ps4game.py
LANGUAGE_PACKS = "language-packs"
RAW, ZSTD = 0, 1

SUPER = struct.Struct("<4sHHQQ32sQQII16s32s")   # 0x80
TOC_HEAD = struct.Struct("<4sIQQQQQ")            # 0x30
PACKAGE = struct.Struct("<QIIIIBBHIQI20x")       # 0x40
DIR = struct.Struct("<IIIIQ")                    # 0x18
FILE = struct.Struct("<IIQQQ32sBBH12x")          # 0x50
CHUNK = 8 << 20

DONE = ".nup-unpacked"     # in the unpacked folder, written last: which .nup it came from


class NupError(Exception):
    """Not a .nup this reader can take, or a damaged one: the message says which."""


class Package:
    def __init__(self, record):
        (self.title_id, self.root, self.exefs, self.romfs, self.version, self.kind, self.flags,
         _, _, self.meta_offset, self.meta_size) = record

    @property
    def name(self):
        kind = KINDS[self.kind] if self.kind < len(KINDS) else f"kind {self.kind}"
        return f"{kind} {self.title_id:016X} v{self.version}"


class File:
    __slots__ = ("size", "offset", "stored", "sha256", "codec")

    def __init__(self, size, offset, stored, sha256, codec):
        self.size, self.offset, self.stored, self.sha256, self.codec = size, offset, stored, sha256, codec


def _name(raw):
    """A file or folder name from the table, refused when it could leave the folder it is
    unpacked into (SPEC.md 6.1: names are labels, not paths)."""
    try:
        name = raw.decode("utf-8")
    except UnicodeDecodeError:
        raise NupError("a name in the table is not UTF-8")
    if name in ("", ".", "..") or any(c in name for c in "/\\:\0"):
        raise NupError(f"a name in the table is not a plain file name: {name!r}")
    return name


class Nup:
    def __init__(self, path):
        self.path = os.path.abspath(path)
        self.size = os.path.getsize(self.path)
        with open(self.path, "rb") as f:
            head = f.read(SUPER.size)
            if len(head) < SUPER.size or head[:4] != MAGIC:
                raise NupError(f"{path} is not a .nup (format version 1)")
            (_, header_size, _, toc_offset, toc_size, toc_sha, self.blob_offset, file_size, package_count,
             flags, self.uuid, _) = SUPER.unpack(head)
            if file_size != self.size:
                raise NupError(f"{path} is {self.size:,} bytes, but its header says {file_size:,}: "
                               "it was cut short or changed. Copy or make it again.")
            if (header_size < SUPER.size or toc_offset != header_size or self.blob_offset % 16
                    or self.blob_offset < toc_offset + toc_size or self.blob_offset > self.size or flags
                    or not package_count):
                raise NupError(f"{path}'s header is not one this reader takes")
            f.seek(toc_offset)
            toc = f.read(toc_size)
        if len(toc) != toc_size or hashlib.sha256(toc).digest() != toc_sha:
            raise NupError(f"{path}'s table of contents does not match its checksum: the file is damaged")
        self._read_toc(toc, package_count)

    def _read_toc(self, toc, package_count):
        magic, count, dir_count, file_count, pool_off, pool_size, _ = TOC_HEAD.unpack_from(toc, 0)
        if magic != TOC_MAGIC or count != package_count:
            raise NupError("its table of contents is not one this reader takes")
        at = TOC_HEAD.size
        try:
            self.packages = [Package(PACKAGE.unpack_from(toc, at + i * PACKAGE.size)) for i in range(count)]
            at += count * PACKAGE.size
            dirs = [DIR.unpack_from(toc, at + i * DIR.size) for i in range(dir_count)]
            at += dir_count * DIR.size
            files = [FILE.unpack_from(toc, at + i * FILE.size) for i in range(file_count)]
            at += file_count * FILE.size
            slots = sum(d[3] for d in dirs)
            children = struct.unpack_from(f"<{slots}I", toc, at)
        except struct.error:
            raise NupError("its table of contents is shorter than it says")
        if pool_off + pool_size > len(toc):
            raise NupError("its table of contents is shorter than it says")
        pool = toc[pool_off:pool_off + pool_size]

        def text(off, length):
            if off + length > len(pool):
                raise NupError("a name in the table is out of bounds")
            return pool[off:off + length]

        self.dirs = [(text(d[0], d[1]), d[2], d[3]) for d in dirs]
        self.files = []
        for name_off, name_len, size, offset, stored, sha, codec, codec_flags, _ in files:
            if codec not in (RAW, ZSTD) or codec_flags:
                raise NupError(f"a file is stored with codec {codec}, which this reader does not know")
            if stored and (offset < self.blob_offset or offset + stored > self.size):
                raise NupError("a file's bytes lie outside the .nup")
            if codec == RAW and stored != size:
                raise NupError("a stored file's size does not match")
            self.files.append((text(name_off, name_len), File(size, offset, stored, sha, codec)))
        self.children = children
        for p in self.packages:
            for d in (p.root, p.exefs, p.romfs):
                if d != NO_DIR and d >= len(self.dirs):
                    raise NupError("a package names a folder that is not in the table")

    def walk(self, dir_index, prefix=(), depth=0):
        """(path parts, File) for each file under a folder."""
        if depth > 64:
            raise NupError("its folders nest too deep")
        _, first, count = self.dirs[dir_index]
        if first + count > len(self.children):
            raise NupError("a folder's entries lie outside the table")
        for node in self.children[first:first + count]:
            if node < len(self.dirs):
                yield from self.walk(node, prefix + (_name(self.dirs[node][0]),), depth + 1)
            elif node - len(self.dirs) < len(self.files):
                name, record = self.files[node - len(self.dirs)]
                yield prefix + (_name(name),), record
            else:
                raise NupError("a folder lists an entry that is not in the table")

    def game(self):
        """The game's files: the base package's, then each update's over them by path, in version
        order. Returns ({relative path: File}, [the packages used])."""
        bases = [p for p in self.packages if p.kind == BASE]
        if len(bases) > 1:
            raise NupError("it holds more than one base game")
        used = bases + sorted((p for p in self.packages if p.kind == UPDATE), key=lambda p: p.version)
        if not used:
            raise NupError("it holds no game and no update, only other content (DLC)")
        files = {}
        for package in used:
            for part in (package.exefs, package.romfs):
                if part == NO_DIR:
                    continue
                top = "exefs" if part == package.exefs else "romfs"
                for parts, record in self.walk(part, (top,)):
                    files["/".join(parts)] = record
        packs = self.language_packs()
        for package, pack in packs:
            files.update(pack)
        return files, used + [p for p, _ in packs]

    def language_packs(self):
        """[(package, {relative path: File})] for each language pack (add-on content whose RomFS
        holds a language's archives), its updates laid over it, under language-packs/<title ID>/."""
        found = {}
        addons = sorted((p for p in self.packages if p.kind in (ADDON, ADDON_UPDATE) and p.romfs != NO_DIR),
                        key=lambda p: (p.title_id, p.kind, p.version))
        for package in addons:
            for parts, record in self.walk(package.romfs):
                if LANGUAGE_CPK.match(parts[-1]):
                    pack = found.setdefault(package.title_id, (package, {}))[1]
                    pack[f"{LANGUAGE_PACKS}/{package.title_id:016X}/{parts[-1]}"] = record
        return [found[t] for t in sorted(found)]


def decompressor():
    """A function that takes zstd bytes and returns what they hold, fed a frame in pieces; None
    when this Python has no zstd."""
    try:
        from compression import zstd
        return zstd.ZstdDecompressor().decompress
    except ImportError:
        pass
    try:
        import zstandard
        return zstandard.ZstdDecompressor().decompressobj().decompress
    except ImportError:
        return None


def has_zstd():
    return decompressor() is not None


def _write(src, record, path):
    """One file, checked against its SHA-256, written to path.part and then renamed, so a file
    that is there is whole."""
    part = path + ".part"
    digest = hashlib.sha256()
    written = 0
    unpack = decompressor() if record.codec == ZSTD else (lambda b: b)
    if unpack is None:
        raise NupError("its files are zstd-compressed, which needs Python 3.14 or the zstandard package")
    src.seek(record.offset)
    left = record.stored
    with open(part, "wb") as out:
        while left:
            piece = src.read(min(CHUNK, left))
            if not piece:
                raise NupError("the .nup ends inside a file: it was cut short")
            left -= len(piece)
            try:
                data = unpack(piece)
            except Exception as e:  # zstd's own errors differ between the two modules
                raise NupError(f"{path}: its compressed bytes are damaged ({e})")
            digest.update(data)
            written += len(data)
            out.write(data)
    if written != record.size or digest.digest() != record.sha256:
        os.remove(part)
        raise NupError(f"{path} does not match its checksum in the .nup: the file is damaged")
    os.replace(part, path)


def identity(nup):
    """What DONE holds: the .nup's path, size and content ID, and whether its language packs
    were unpacked too (a folder unpacked before they were read is unpacked again)."""
    packs = "language-packs\n" if nup.language_packs() else ""
    return f"{nup.path}\n{nup.size}\n{nup.uuid.hex()}\n{packs}"


def unpacked(nup, out):
    done = os.path.join(out, DONE)
    return os.path.isfile(done) and open(done).read() == identity(nup)


def unpack(nup, out, on_progress=None):
    """Unpacks the game (Nup.game) into out. A file already there at its full size is kept, so
    an unpack that was cut short goes on where it stopped; anything else in out is removed when
    its DONE says another .nup, or out holds a file the .nup does not have."""
    if unpacked(nup, out):
        return
    files, _ = nup.game()
    os.makedirs(out, exist_ok=True)
    done = os.path.join(out, DONE)
    if os.path.exists(done):
        os.remove(done)
    wanted = {os.path.normpath(os.path.join(out, *p.split("/"))) for p in files}
    for root, dirs, names in os.walk(out, topdown=False):
        for name in names:
            path = os.path.join(root, name)
            if path not in wanted:
                os.remove(path)
        if root != out and not os.listdir(root):
            os.rmdir(root)
    total = sum(r.size for r in files.values()) or 1
    so_far = 0
    with open(nup.path, "rb") as src:
        for rel, record in sorted(files.items()):
            path = os.path.join(out, *rel.split("/"))
            os.makedirs(os.path.dirname(path), exist_ok=True)
            if not (os.path.isfile(path) and os.path.getsize(path) == record.size):
                _write(src, record, path)
            so_far += record.size
            if on_progress:
                on_progress(so_far / total, rel)
    with open(done, "w") as f:
        f.write(identity(nup))


def game_size(nup):
    files, _ = nup.game()
    return sum(r.size for r in files.values())


def main(argv):
    if len(argv) < 2 or argv[0] not in ("info", "unpack") or (argv[0] == "unpack" and len(argv) != 3):
        print(__doc__.split("\n\n")[-2], file=sys.stderr)
        return 2
    try:
        nup = Nup(argv[1])
        if argv[0] == "info":
            for p in nup.packages:
                print(p.name)
            files, used = nup.game()
            print(f"game: {', '.join(p.name for p in used)}; {len(files):,} files, "
                  f"{sum(r.size for r in files.values()):,} bytes")
            return 0
        unpack(nup, argv[2], lambda f, rel: print(f"{f * 100:5.1f}% {rel}", flush=True))
    except NupError as e:
        print(e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

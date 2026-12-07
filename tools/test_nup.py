# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for tools/nup.py, with .nup files written here by pack(), which follows SPEC.md
(format version 1). Run from tools/: python3 -m unittest test_nup

pack() is also how a .nup can be made from extracted folders to try the setup with:
    python3 tools/test_nup.py pack out.nup --base DIR [--update VERSION DIR ...] [--raw]
"""
import hashlib
import os
import shutil
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import nup  # noqa: E402

try:
    from compression import zstd as _zstd
except ImportError:
    _zstd = None

TITLE = 0x01001B300B9BE000


def _tree(source):
    """{relative path: bytes, or a path on disk} as nested dicts."""
    root = {}
    for rel, content in source.items():
        node = root
        parts = rel.split("/")
        for part in parts[:-1]:
            node = node.setdefault(part, {})
        node[parts[-1]] = content
    return root


def pack(path, packages, compress=True):
    """Writes a .nup. packages: [(kind, title_id, version, {"exefs/main": bytes or a file path,
    "romfs/...": ...})]. Equal files share their bytes, as SPEC.md 3.6 says they should."""
    pool, names = bytearray(), {}

    def name(text):
        raw = text.encode()
        if raw not in names:
            names[raw] = (len(pool), len(raw))
            pool.extend(raw)
        return names[raw]

    dirs, files, children, records = [], [], [], []
    queue = []
    for kind, title, version, source in packages:
        tree = _tree(source)
        root = len(dirs)
        dirs.append(["", tree])
        queue.append(root)
        records.append([title, root, None, None, version, kind])
    # Folders breadth first, so each folder's entries are one run of children[]; files after.
    at = 0
    while at < len(dirs):
        _, node = dirs[at]
        for key in sorted(node, key=lambda k: k.encode()):
            if isinstance(node[key], dict):
                dirs.append([key, node[key]])
        at += 1
    index = {id(d[1]): i for i, d in enumerate(dirs)}
    layout = []
    for i, (_, node) in enumerate(dirs):
        first = len(children)
        for key in sorted(node, key=lambda k: k.encode()):
            if isinstance(node[key], dict):
                children.append(index[id(node[key])])
            else:
                files.append((key, node[key]))
                children.append(-len(files))     # a file: fixed once the folder count is known
        layout.append((first, len(children) - first))
    children = [c if c >= 0 else len(dirs) + (-c - 1) for c in children]
    for record in records:
        tree = dirs[record[1]][1]
        record[2] = index[id(tree["exefs"])] if "exefs" in tree else nup.NO_DIR
        record[3] = index[id(tree["romfs"])] if "romfs" in tree else nup.NO_DIR

    toc_size = (nup.TOC_HEAD.size + len(records) * nup.PACKAGE.size + len(dirs) * nup.DIR.size
                + len(files) * nup.FILE.size + 4 * len(children))
    name_offsets = [name(d[0]) for d in dirs], [name(f[0]) for f in files]
    pool_off = toc_size
    toc_size += len(pool)
    blob_offset = nup.SUPER.size + toc_size
    blob_offset += -blob_offset % 16

    # The files' bytes, after the table: each extent 16-aligned, shared when the contents are
    # equal. A file on disk is read in pieces; one under 256 MB is compressed when that helps.
    extents, file_records = {}, []
    with open(path, "wb") as f:
        f.seek(blob_offset)
        for key, content in files:
            sha, size = hashlib.sha256(), 0
            for piece in _pieces(content):
                sha.update(piece)
                size += len(piece)
            sha = sha.digest()
            if not size:
                file_records.append((key, 0, 0, 0, sha, nup.RAW))
                continue
            if sha not in extents:
                f.write(b"\0" * (-f.tell() % 16))
                offset, codec = f.tell(), nup.RAW
                squeezed = None
                if compress and _zstd and size < 256 << 20:
                    data = b"".join(_pieces(content))
                    squeezed = _zstd.compress(data, level=1)
                    if len(squeezed) >= size:
                        squeezed = None
                if squeezed is not None:
                    f.write(squeezed)
                    codec = nup.ZSTD
                else:
                    for piece in _pieces(content):
                        f.write(piece)
                extents[sha] = (offset, f.tell() - offset, codec)
            offset, stored, codec = extents[sha]
            file_records.append((key, size, offset, stored, sha, codec))
        file_size = f.tell()

        toc = bytearray(nup.TOC_HEAD.pack(nup.TOC_MAGIC, len(records), len(dirs), len(files), pool_off,
                                          len(pool), 0))
        standalone = not any(r[5] == nup.BASE for r in records)
        for title, root, exefs, romfs, version, kind in records:
            flags = 1 if kind == nup.UPDATE and standalone else 0
            toc += nup.PACKAGE.pack(title, root, exefs, romfs, version, kind, flags, 0, 0, 0, 0)
        for (first, count), (off, length) in zip(layout, name_offsets[0]):
            toc += nup.DIR.pack(off, length, first, count, 0)
        for (key, size, offset, stored, sha, codec), (off, length) in zip(file_records, name_offsets[1]):
            toc += nup.FILE.pack(off, length, size, offset, stored, sha, codec, 0, 0)
        toc += struct.pack(f"<{len(children)}I", *children)
        toc += pool
        assert len(toc) == toc_size
        uuid = hashlib.sha256(b"".join(struct.pack("<QIB", r[0], r[4], r[5]) for r in records)).digest()[:16]
        f.seek(0)
        f.write(nup.SUPER.pack(nup.MAGIC, nup.SUPER.size, 1, nup.SUPER.size, toc_size,
                               hashlib.sha256(toc).digest(), blob_offset, file_size, len(records), 0, uuid,
                               b"\0" * 32))
        f.write(toc)


def _pieces(content):
    if isinstance(content, bytes):
        yield content
        return
    with open(content, "rb") as f:
        while piece := f.read(8 << 20):
            yield piece


def folder_files(folder):
    """{"exefs/...": path, "romfs/...": path} for an extracted copy."""
    out = {}
    for top in ("exefs", "romfs"):
        base = os.path.join(folder, top)
        for root, _, names in os.walk(base):
            for n in names:
                if n == ".DS_Store":
                    continue
                full = os.path.join(root, n)
                out[top + "/" + os.path.relpath(full, base).replace(os.sep, "/")] = full
    return out


class NupTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def make(self, packages, compress=True, name="game.nup"):
        path = os.path.join(self.tmp, name)
        pack(path, packages, compress)
        return path

    def read(self, folder, rel):
        with open(os.path.join(folder, *rel.split("/")), "rb") as f:
            return f.read()

    BASE = {"exefs/main": b"NSO0 base program", "exefs/main.npdm": b"npdm",
            "romfs/CPKs/Common.cpk": b"common " * 1000, "romfs/CPKs/Old.cpk": b"old",
            "romfs/empty.txt": b""}
    UPDATE = {"exefs/main": b"NSO0 2.7.7 program", "romfs/CPKs/Common.cpk": b"common " * 1000,
              "romfs/Update/CPKs/Patch2_7_7.cpk": b"patch " * 500}

    def test_update_over_base(self):
        path = self.make([(nup.BASE, TITLE, 0, self.BASE), (nup.UPDATE, TITLE | 0x800, 0x70000, self.UPDATE)])
        out = os.path.join(self.tmp, "out")
        n = nup.Nup(path)
        self.assertEqual([p.kind for p in n.packages], [nup.BASE, nup.UPDATE])
        nup.unpack(n, out)
        self.assertEqual(self.read(out, "exefs/main"), b"NSO0 2.7.7 program")
        self.assertEqual(self.read(out, "exefs/main.npdm"), b"npdm")
        self.assertEqual(self.read(out, "romfs/CPKs/Old.cpk"), b"old")
        self.assertEqual(self.read(out, "romfs/Update/CPKs/Patch2_7_7.cpk"), b"patch " * 500)
        self.assertEqual(self.read(out, "romfs/empty.txt"), b"")
        self.assertTrue(nup.unpacked(n, out))

    def test_updates_in_version_order(self):
        newer = {"exefs/main": b"newer"}
        path = self.make([(nup.UPDATE, TITLE, 0x70000, newer), (nup.BASE, TITLE, 0, self.BASE),
                          (nup.UPDATE, TITLE, 0x10000, {"exefs/main": b"older"})])
        out = os.path.join(self.tmp, "out")
        nup.unpack(nup.Nup(path), out)
        self.assertEqual(self.read(out, "exefs/main"), b"newer")

    def test_update_only(self):
        path = self.make([(nup.UPDATE, TITLE | 0x800, 0x70000, self.UPDATE)])
        files, used = nup.Nup(path).game()
        self.assertIn("romfs/Update/CPKs/Patch2_7_7.cpk", files)

    def test_raw(self):
        path = self.make([(nup.BASE, TITLE, 0, self.BASE)], compress=False)
        out = os.path.join(self.tmp, "out")
        nup.unpack(nup.Nup(path), out)
        self.assertEqual(self.read(out, "romfs/CPKs/Common.cpk"), b"common " * 1000)

    @unittest.skipUnless(_zstd, "needs Python 3.14's compression.zstd to write zstd files")
    def test_zstd_is_used_and_shared(self):
        path = self.make([(nup.BASE, TITLE, 0, self.BASE), (nup.UPDATE, TITLE, 1, self.UPDATE)])
        n = nup.Nup(path)
        common = [r for name, r in n.files if name == b"Common.cpk"]
        self.assertEqual(len(common), 2)
        self.assertEqual(common[0].codec, nup.ZSTD)
        self.assertEqual(common[0].offset, common[1].offset)

    def test_damaged_file_is_refused(self):
        path = self.make([(nup.BASE, TITLE, 0, self.BASE)], compress=False)
        n = nup.Nup(path)
        record = next(r for name, r in n.files if name == b"Old.cpk")
        with open(path, "r+b") as f:
            f.seek(record.offset)
            f.write(b"OLD")
        with self.assertRaisesRegex(nup.NupError, "checksum"):
            nup.unpack(nup.Nup(path), os.path.join(self.tmp, "out"))

    def test_damaged_table_is_refused(self):
        path = self.make([(nup.BASE, TITLE, 0, self.BASE)])
        with open(path, "r+b") as f:
            f.seek(nup.SUPER.size + 0x30)
            f.write(b"\xff")
        with self.assertRaisesRegex(nup.NupError, "damaged"):
            nup.Nup(path)

    def test_cut_short_is_refused(self):
        path = self.make([(nup.BASE, TITLE, 0, self.BASE)])
        with open(path, "r+b") as f:
            f.truncate(os.path.getsize(path) - 1)
        with self.assertRaisesRegex(nup.NupError, "cut short"):
            nup.Nup(path)

    def test_not_a_nup(self):
        path = os.path.join(self.tmp, "x.nup")
        with open(path, "wb") as f:
            f.write(b"PK\x03\x04" + b"\0" * 200)
        with self.assertRaisesRegex(nup.NupError, "not a .nup"):
            nup.Nup(path)

    def test_names_cannot_leave_the_folder(self):
        for bad in ("..", "a\\b", "c:d"):
            path = self.make([(nup.BASE, TITLE, 0, {"romfs/" + bad: b"x", "exefs/main": b"m"})], name="bad.nup")
            with self.assertRaisesRegex(nup.NupError, "plain file name"):
                nup.Nup(path).game()

    def test_unpack_again_keeps_whole_files_and_removes_others(self):
        path = self.make([(nup.BASE, TITLE, 0, self.BASE)])
        out = os.path.join(self.tmp, "out")
        os.makedirs(os.path.join(out, "romfs", "stray"))
        with open(os.path.join(out, "romfs", "stray", "x"), "w") as f:
            f.write("x")
        n = nup.Nup(path)
        nup.unpack(n, out)
        self.assertFalse(os.path.exists(os.path.join(out, "romfs", "stray")))
        # Cut short after one file: the next run keeps it and writes the rest.
        os.remove(os.path.join(out, nup.DONE))
        os.remove(os.path.join(out, "romfs", "CPKs", "Old.cpk"))
        kept = os.path.join(out, "exefs", "main")
        before = os.stat(kept).st_mtime_ns
        nup.unpack(n, out)
        self.assertEqual(os.stat(kept).st_mtime_ns, before)
        self.assertEqual(self.read(out, "romfs/CPKs/Old.cpk"), b"old")

    def test_language_packs_are_unpacked(self):
        japanese = {"romfs/jpJP_Common.cpk": b"ja common", "romfs/jpJP_Act1.cpk": b"ja act1",
                    "romfs/readme.txt": b"no", "romfs/Other.cpk": b"no"}
        cosmetic = {"romfs/Wings.cpk": b"no"}
        path = self.make([(nup.BASE, TITLE, 0, self.BASE), (nup.UPDATE, TITLE | 0x800, 0x70000, self.UPDATE),
                          (nup.ADDON, TITLE + 0x1001, 0, japanese), (nup.ADDON, TITLE + 0x1002, 0, cosmetic)])
        n = nup.Nup(path)
        files, used = n.game()
        folder = f"{nup.LANGUAGE_PACKS}/{TITLE + 0x1001:016X}"
        self.assertEqual(sorted(k for k in files if k.startswith(nup.LANGUAGE_PACKS)),
                         [f"{folder}/jpJP_Act1.cpk", f"{folder}/jpJP_Common.cpk"])
        self.assertEqual(len(used), 3)
        out = os.path.join(self.tmp, "out")
        nup.unpack(n, out)
        self.assertEqual(self.read(out, f"{folder}/jpJP_Common.cpk"), b"ja common")
        with open(os.path.join(out, nup.DONE)) as f:
            self.assertIn("language-packs", f.read())

    def test_no_language_pack_keeps_the_old_marker(self):
        path = self.make([(nup.BASE, TITLE, 0, self.BASE)])
        n = nup.Nup(path)
        self.assertEqual(nup.identity(n), f"{n.path}\n{n.size}\n{n.uuid.hex()}\n")

    def test_dlc_only_is_refused(self):
        path = self.make([(2, TITLE | 0x1001, 0, {"romfs/dlc.cpk": b"d"})])
        with self.assertRaisesRegex(nup.NupError, "no game"):
            nup.Nup(path).game()


def main(argv):
    import argparse
    ap = argparse.ArgumentParser(description="pack extracted folders into a .nup for testing")
    ap.add_argument("command", choices=["pack"])
    ap.add_argument("out")
    ap.add_argument("--base")
    ap.add_argument("--update", nargs=2, action="append", default=[], metavar=("VERSION", "DIR"))
    ap.add_argument("--raw", action="store_true")
    a = ap.parse_args(argv)
    packages = [(nup.BASE, TITLE, 0, folder_files(a.base))] if a.base else []
    packages += [(nup.UPDATE, TITLE | 0x800, int(v), folder_files(d)) for v, d in a.update]
    pack(a.out, packages, not a.raw)


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "pack":
        main(sys.argv[1:])
    else:
        unittest.main()

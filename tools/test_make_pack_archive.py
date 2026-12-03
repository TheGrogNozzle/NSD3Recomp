#!/usr/bin/env python3
"""Tests for make_pack_archive.py: python3 -m unittest tools/test_make_pack_archive.py"""
import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_pack_archive as m  # noqa: E402


class PackArchiveTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.folder = self.tmp.name
        self.files = {
            "Particle/1.prt": b"particle one",
            "Particle/2.prt": b"",
            "SoundBank/Bank/0000.ogg": bytes(range(256)) * 5,
            "index.txt": b"48 102100 Arena\n",
        }
        for rel, data in self.files.items():
            path = os.path.join(self.folder, *rel.split("/"))
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as f:
                f.write(data)
        with open(os.path.join(self.folder, ".DS_Store"), "wb") as f:
            f.write(b"clutter")
        self.output = os.path.join(self.folder, m.NAME)
        m.build(self.folder, self.output)

    def tearDown(self):
        self.tmp.cleanup()

    def test_every_file_reads_back(self):
        entries = m.read_index(self.output)
        self.assertEqual(set(entries), set(self.files))
        with open(self.output, "rb") as f:
            for rel, (offset, size) in entries.items():
                self.assertEqual(offset % m.ALIGN, 0)
                f.seek(offset)
                self.assertEqual(f.read(size), self.files[rel])

    def test_header(self):
        with open(self.output, "rb") as f:
            magic, index_at, index_size, count, zero = m.HEADER.unpack(f.read(m.HEADER.size))
        self.assertEqual(magic, b"D3PACK1\0")
        self.assertEqual(count, len(self.files))
        self.assertEqual(zero, 0)
        self.assertEqual(index_at + index_size, os.path.getsize(self.output))

    def test_rebuild_leaves_the_archive_out(self):
        m.build(self.folder, self.output)  # the archive now sits in the folder
        self.assertEqual(set(m.read_index(self.output)), set(self.files))

    def test_check_passes(self):
        self.assertEqual(m.check(self.folder, self.output), 0)


if __name__ == "__main__":
    unittest.main()

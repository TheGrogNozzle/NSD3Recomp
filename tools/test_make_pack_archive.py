#!/usr/bin/env python3
"""Tests for make_pack_archive.py: cd tools && python3 -m unittest test_make_pack_archive"""
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_pack_archive as m  # noqa: E402

FILES = {
    "Particle/1.prt": b"particle one",
    "Particle/2.prt": b"",
    "SoundBank/Bank/0000.ogg": bytes(range(256)) * 5,
    "Textures/enUS/7.tex": b"x" * 100,
}
LOOSE = {"index.txt": b"48 102100 Arena\n", "ps4pack.txt": b"# manifest\n"}


def make_folder(root):
    for rel, data in {**FILES, **LOOSE}.items():
        path = os.path.join(root, *rel.split("/"))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)
    with open(os.path.join(root, ".DS_Store"), "wb") as f:
        f.write(b"clutter")


def contents(path):
    entries = m.read_index(path)
    out = {}
    with open(path, "rb") as f:
        for rel, (offset, size) in entries.items():
            assert offset % m.ALIGN == 0, rel
            f.seek(offset)
            out[rel] = f.read(size)
    return out


class BuildTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.folder = self.tmp.name
        make_folder(self.folder)
        self.output = os.path.join(self.folder, m.NAME)

    def tearDown(self):
        self.tmp.cleanup()

    def test_copy_keeps_the_files_and_leaves_text_files_out(self):
        m.build(self.folder, self.output)
        self.assertEqual(contents(self.output), FILES)
        for rel in {**FILES, **LOOSE}:
            self.assertTrue(os.path.exists(os.path.join(self.folder, rel)), rel)
        self.assertEqual(m.check(self.folder, self.output), 0)

    def test_header_points_at_the_index_at_the_end(self):
        m.build(self.folder, self.output)
        with open(self.output, "rb") as f:
            magic, index_at, index_size, count, zero = m.HEADER.unpack(f.read(m.HEADER.size))
        self.assertEqual((magic, count, zero), (m.MAGIC, len(FILES), 0))
        self.assertEqual(index_at + index_size, os.path.getsize(self.output))

    def test_rebuild_leaves_the_archive_out(self):
        m.build(self.folder, self.output)
        m.build(self.folder, self.output)
        self.assertEqual(contents(self.output), FILES)

    def test_move_deletes_what_it_archived(self):
        m.build(self.folder, self.output, move=True)
        self.assertEqual(contents(self.output), FILES)
        self.assertEqual(sorted(os.listdir(self.folder)), sorted([".DS_Store", m.NAME, *LOOSE]))

    def test_move_checkpoints_delete_only_committed_files(self):
        removed_before_commit = []
        real_remove = os.remove

        def remove(path):
            # Every file deleted must already be in the index on disk.
            entries = m.read_index(self.output) or {}
            rel = os.path.relpath(path, self.folder).replace(os.sep, "/")
            if rel not in entries:
                removed_before_commit.append(rel)
            real_remove(path)

        with mock.patch.object(m, "CHECKPOINT", 1), mock.patch.object(m.os, "remove", remove):
            m.build(self.folder, self.output, move=True)
        self.assertEqual(removed_before_commit, [])
        self.assertEqual(contents(self.output), FILES)

    def test_move_finishes_a_stopped_run(self):
        # A run that moved one file and stopped: the archive holds it, the rest are files.
        w = m.ArchiveWriter(self.output)
        w.add_file("Particle/1.prt", os.path.join(self.folder, "Particle", "1.prt"))
        w.close()
        os.remove(os.path.join(self.folder, "Particle", "1.prt"))
        m.build(self.folder, self.output, move=True)
        self.assertEqual(contents(self.output), FILES)


class WriterTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.tmp.name, m.NAME)

    def tearDown(self):
        self.tmp.cleanup()

    def test_no_index_until_the_first_commit(self):
        w = m.ArchiveWriter(self.path)
        w.add("a/1", b"one")
        w.f.flush()
        self.assertIsNone(m.read_index(self.path))
        w.close()
        self.assertEqual(contents(self.path), {"a/1": b"one"})

    def test_reopen_adds_and_replaces_ignoring_case(self):
        w = m.ArchiveWriter(self.path)
        w.add("a/One", b"first")
        w.add("a/2", b"two")
        w.close()
        w = m.ArchiveWriter(self.path)
        self.assertTrue(w.has("A/ONE"))
        w.add("a/one", b"second")
        w.add("b/3", b"three")
        w.remove("a/2")
        w.close()
        self.assertEqual(contents(self.path), {"a/one": b"second", "b/3": b"three"})

    def test_adding_the_same_bytes_again_writes_nothing(self):
        w = m.ArchiveWriter(self.path)
        w.add("a", b"x" * 1000)
        w.close()
        size = os.path.getsize(self.path)
        w = m.ArchiveWriter(self.path)
        w.add("A", b"x" * 1000)     # same bytes, any case
        w.add("b", b"new")
        w.close()
        self.assertLess(os.path.getsize(self.path), size + 200)
        self.assertEqual(contents(self.path), {"a": b"x" * 1000, "b": b"new"})

    def test_compact_removes_dead_space(self):
        w = m.ArchiveWriter(self.path)
        w.add("a", b"x" * 1000)
        w.add("a", b"y" * 10)
        w.commit()
        self.assertGreater(w.dead(), 1000)
        w.compact()
        self.assertLess(w.dead(), 100)
        w.f.close()
        self.assertEqual(contents(self.path), {"a": b"y" * 10})

    def test_a_stopped_write_keeps_the_last_commit(self):
        w = m.ArchiveWriter(self.path)
        w.add("kept", b"kept")
        w.commit()
        w.add("lost", b"never committed")
        w.f.close()             # stops without a commit
        self.assertEqual(contents(self.path), {"kept": b"kept"})


if __name__ == "__main__":
    unittest.main()

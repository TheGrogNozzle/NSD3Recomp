# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for RecompLauncher's games list layout in tools/release.py (prepare_games and
move_old_layout). Run from tools/: python3 -m unittest test_games_layout

No game file is used: the "build" is a mocked setup run that writes built.txt, and saves are
marker files the test makes."""
import contextlib
import io
import os
import pathlib
import sys
import tempfile
import types
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import release  # noqa: E402


def args(data, **k):
    a = dict(data=str(data), switch=None, ps4=None, update=None, voices=None, server=False)
    a.update(k)
    return types.SimpleNamespace(**a)


def tree(root):
    """Every file under root with its text, by relative path."""
    return {str(p.relative_to(root)): p.read_text() for p in sorted(root.rglob("*")) if p.is_file()}


class Tests(unittest.TestCase):
    def setUp(self):
        self.data = pathlib.Path(tempfile.mkdtemp())
        self.runs = []

        def fake_run(command, env=None):
            self.runs.append((command, env.get("D3_MODS_FILE")))
            folder = pathlib.Path(next(a for a in command if a.startswith("--data="))[7:])
            folder.mkdir(parents=True, exist_ok=True)
            (folder / "built.txt").write_text("built")
            return types.SimpleNamespace(returncode=0)

        patch = mock.patch.object(release.subprocess, "run", fake_run)
        patch.start()
        self.addCleanup(patch.stop)

    def write(self, rel, text):
        path = self.data / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)

    def prepare(self, **k):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            try:
                code = release.prepare_games(args(self.data, **k))
            except release.Stop as e:
                print(e)
                code = 1
        return code, out.getvalue()

    def flat_ps4(self):
        """A PS4 game set up by v0.4.17 to v0.4.20: its files at the data folder's top."""
        self.write("built.txt", "flat")
        self.write("build/d3.exe", "flat build")
        self.write("saves/hero", "current save")
        self.write("saves/mods.txt", "fps = 1\n")

    def test_flat_layout_moves_with_its_saves(self):
        self.flat_ps4()
        code, _ = self.prepare(ps4="copy")
        self.assertEqual(code, 0)
        self.assertEqual((self.data / "ps4" / "saves" / "hero").read_text(), "current save")
        self.assertFalse((self.data / "saves").exists())
        self.assertEqual((self.data / "mods.txt").read_text(), "fps = 1\n")
        self.assertEqual((self.data / "games.txt").read_text().split(), ["ps4"])
        self.assertEqual(self.runs[-1][1], str((self.data / "mods.txt").resolve()))

    def test_emptied_folder_left_by_v0417_is_filled(self):
        self.flat_ps4()
        (self.data / "ps4").mkdir()
        code, _ = self.prepare(ps4="copy")
        self.assertEqual(code, 0)
        self.assertEqual((self.data / "ps4" / "saves" / "hero").read_text(), "current save")

    def test_two_save_folders_stop_before_anything_moves(self):
        self.flat_ps4()
        self.write("ps4/saves/hero", "older save")
        before = tree(self.data)
        code, out = self.prepare(ps4="copy")
        self.assertEqual(code, 1)
        self.assertIn("moved nothing", out)
        self.assertEqual(tree(self.data), before)
        self.assertEqual(self.runs, [])
        # Running setup again stops the same way, still touching nothing.
        code, _ = self.prepare(ps4="copy")
        self.assertEqual((code, tree(self.data)), (1, before))

    def test_older_build_in_folder_also_stops(self):
        self.flat_ps4()
        self.write("ps4/built.txt", "older")
        before = tree(self.data)
        code, _ = self.prepare(ps4="copy")
        self.assertEqual((code, tree(self.data)), (1, before))

    def test_second_copy_keeps_the_first(self):
        self.flat_ps4()
        self.assertEqual(self.prepare(ps4="copy")[0], 0)
        self.assertEqual(self.prepare(switch="copy.nup")[0], 0)
        self.assertEqual((self.data / "games.txt").read_text().split(), ["switch", "ps4"])
        self.assertEqual((self.data / "ps4" / "saves" / "hero").read_text(), "current save")


if __name__ == "__main__":
    unittest.main()

# SPDX-License-Identifier: GPL-3.0-or-later
"""How the setup step finds the player's PS4 folders (tools/release.py copy_folders,
tools/ps4/ps4pack.py game_folders and read_sfo), on small made-up folders: no game data."""
import contextlib
import io
from pathlib import Path
import struct
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / "ps4"))
import release  # noqa: E402
from ps4pack import game_folders, read_sfo  # noqa: E402


def sfo(values):
    """A param.sfo holding values (str as UTF-8 text, int as a 32-bit integer)."""
    keys, data, entries = b"", b"", []
    for k, v in values.items():
        raw = struct.pack("<I", v) if isinstance(v, int) else v.encode() + b"\0"
        size = (len(raw) + 3) & ~3
        entries.append(struct.pack("<HHIII", len(keys), 0x0404 if isinstance(v, int) else 0x0204,
                                   len(raw), size, len(data)))
        keys += k.encode() + b"\0"
        data += raw.ljust(size, b"\0")
    keys = keys.ljust((len(keys) + 3) & ~3, b"\0")
    key_start = 20 + 16 * len(entries)
    return (struct.pack("<4sIIII", b"\0PSF", 0x101, key_start, key_start + len(keys), len(entries))
            + b"".join(entries) + keys + data)


class PS4FoldersTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)

    def folder(self, name, category=None, version="01.00", title="CUSA00242", update=False):
        d = self.root / name
        (d / "CPKs").mkdir(parents=True)
        if update:
            (d / "Update" / "CPKs").mkdir(parents=True)
        if category:
            (d / "sce_sys").mkdir()
            (d / "sce_sys" / "param.sfo").write_bytes(
                sfo({"APP_VER": version, "CATEGORY": category, "TITLE_ID": title, "ATTRIBUTE": 0}))
        return str(d)

    def run_copy(self, game, update=None):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            try:
                return release.copy_folders(game, update), out.getvalue()
            except release.Stop:
                return None, out.getvalue()

    def test_read_sfo(self):
        game = self.folder("CUSA00242", "gd")
        self.assertEqual(read_sfo(game), {"APP_VER": "01.00", "CATEGORY": "gd", "TITLE_ID": "CUSA00242",
                                          "ATTRIBUTE": 0})
        self.assertIsNone(read_sfo(self.folder("bare")))
        (self.root / "bare" / "sce_sys").mkdir()
        (self.root / "bare" / "sce_sys" / "param.sfo").write_bytes(b"\0PSF\1")
        self.assertIsNone(read_sfo(str(self.root / "bare")))

    def test_separate_update(self):
        game = self.folder("CUSA00242", "gd")
        upd = self.folder("elsewhere", "gp", "01.47", update=True)
        found, out = self.run_copy(game, upd)
        self.assertEqual(found, [game, upd], out)

    def test_patch_beside_game(self):
        game = self.folder("CUSA00242", "gd")
        upd = self.folder("CUSA00242-patch", "gp", "01.47", update=True)
        self.assertEqual(game_folders([game]), [game, upd])
        found, out = self.run_copy(game)
        self.assertEqual(found, [game, upd], out)

    def test_update_beside_game_any_case(self):
        game = self.folder("CUSA00242", "gd")
        upd = self.folder("CUSA00242-UPDATE", "gp", "01.47", update=True)
        self.assertEqual(self.run_copy(game)[0], [game, upd])

    def test_merged_dump(self):
        # A 1.47 update copied over the game keeps the game's param.sfo (gd, 01.00).
        game = self.folder("CUSA00242", "gd", "01.00", update=True)
        self.assertEqual(self.run_copy(game)[0], [game])

    def test_parent_folder(self):
        game = self.folder("CUSA00242", "gd")
        upd = self.folder("CUSA00242-patch", "gp", "01.47", update=True)
        self.assertEqual(self.run_copy(str(self.root))[0], [game, upd])

    def test_no_param_sfo(self):
        game = self.folder("CUSA00242")
        upd = self.folder("CUSA00242-patch", update=True)
        self.assertEqual(self.run_copy(game)[0], [game, upd])

    def test_update_picked_as_game(self):
        upd = self.folder("CUSA00242-patch", "gp", "01.47", update=True)
        found, out = self.run_copy(upd)
        self.assertIsNone(found)
        self.assertIn("wrong-input game", out)
        self.assertIn("is the update", out)

    def test_game_picked_as_update(self):
        game = self.folder("CUSA00242", "gd")
        other = self.folder("copy", "gd", update=True)
        found, out = self.run_copy(game, other)
        self.assertIsNone(found)
        self.assertIn("wrong-input update", out)
        self.assertIn("is a game, not its update", out)

    def test_wrong_update_version(self):
        game = self.folder("CUSA00242", "gd")
        upd = self.folder("CUSA00242-patch", "gp", "01.46", update=True)
        found, out = self.run_copy(game, upd)
        self.assertIsNone(found)
        self.assertIn("is update 01.46", out)

    def test_update_for_another_title(self):
        game = self.folder("CUSA00242", "gd")
        upd = self.folder("CUSA00243-patch", "gp", "01.47", "CUSA00243", update=True)
        found, out = self.run_copy(game, upd)
        self.assertIsNone(found)
        self.assertIn("is the update for CUSA00243", out)

    def test_no_update(self):
        found, out = self.run_copy(self.folder("CUSA00242", "gd"))
        self.assertIsNone(found)
        self.assertIn("wrong-input update Your copy has no update", out)

    def test_patch_without_update_folder_ignored(self):
        game = self.folder("CUSA00242", "gd")
        self.folder("CUSA00242-patch", "gp", "01.47")  # no Update/CPKs: not the update
        self.assertIsNone(self.run_copy(game)[0])


if __name__ == "__main__":
    unittest.main()

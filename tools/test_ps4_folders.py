# SPDX-License-Identifier: GPL-3.0-or-later
"""How the setup step finds the player's PS4 folders (tools/release.py copy_folders,
tools/ps4/ps4pack.py game_folders and read_sfo) and a Switch copy's folder (switch_copy), on
small made-up folders: no game data."""
import contextlib
import io
import os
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

    def folder(self, name, category=None, version="01.00", title="CUSA00242", update=False, last_patch=True,
               langs=("enUS",)):
        d = self.root / name
        (d / "CPKs").mkdir(parents=True)
        for lang in langs:
            (d / "CPKs" / f"{lang}_Common.cpk").touch()
        if update:
            (d / "Update" / "CPKs").mkdir(parents=True)
            (d / "Update" / "CPKs" / ("Patch2_7_7.cpk" if last_patch else "Patch2_7_6.cpk")).touch()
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

    def test_update_older_than_277(self):
        game = self.folder("CUSA00242", "gd")
        upd = self.folder("CUSA00242-patch", "gp", "01.46", update=True, last_patch=False)
        found, out = self.run_copy(game, upd)
        self.assertIsNone(found)
        self.assertIn("(version 01.46) is older than game version 2.7.7", out)

    def test_european_copy(self):
        # CUSA00433: its update's APP_VER need not be 1.47; the 2.7.7 patch archive is what counts.
        game = self.folder("CUSA00433", "gd", title="CUSA00433", langs=("deDE", "enUS", "frFR"))
        upd = self.folder("CUSA00433-patch", "gp", "01.52", "CUSA00433", update=True)
        found, out = self.run_copy(game)
        self.assertEqual(found, [game, upd], out)
        self.assertIn("CUSA00433 (European), languages deDE, enUS, frFR", out)

    def test_european_update_for_american_game(self):
        game = self.folder("CUSA00242", "gd")
        upd = self.folder("eu-patch", "gp", "01.47", "CUSA00433", update=True)
        found, out = self.run_copy(game, upd)
        self.assertIsNone(found)
        self.assertIn("is the update for CUSA00433, but the game is CUSA00242", out)

    def test_no_english_archives(self):
        game = self.folder("CUSA00433", "gd", title="CUSA00433", langs=("deDE", "enGB"))
        self.folder("CUSA00433-patch", "gp", "01.47", "CUSA00433", update=True, langs=())
        found, out = self.run_copy(game)
        self.assertIsNone(found)
        self.assertIn("no English (enUS) archives", out)
        self.assertIn("Its languages: deDE, enGB.", out)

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
        self.folder("CUSA00242-patch", "gp", "01.47", langs=())  # no Update/CPKs: not the update
        self.assertIsNone(self.run_copy(game)[0])


class SwitchFolderTest(unittest.TestCase):
    """A Switch copy extracted into a folder (release.py switch_copy): exefs/main and romfs/."""

    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)

    def switch(self, magic=b"NSO0", last_patch=True, langs=("enUS",), romfs=True):
        d = self.root / "Diablo III 2.7.7"
        (d / "exefs").mkdir(parents=True)
        (d / "exefs" / "main").write_bytes(magic + bytes(60))
        if romfs:
            (d / "romfs" / "CPKs").mkdir(parents=True)
            (d / "romfs" / "Update" / "CPKs").mkdir(parents=True)
            for lang in langs:
                (d / "romfs" / "CPKs" / f"{lang}_Common.cpk").touch()
            (d / "romfs" / "Update" / "CPKs" / ("Patch2_7_7.cpk" if last_patch else "Patch2_7_6.cpk")).touch()
        return str(d)

    def run_switch(self, game, update=None):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            try:
                return release.switch_copy(game, update), out.getvalue()
            except release.Stop:
                return False, out.getvalue()

    def test_switch_copy(self):
        game = self.switch()
        found, out = self.run_switch(game)
        self.assertEqual(found, os.path.abspath(game))
        self.assertIn("Your copy: Nintendo Switch", out)
        # Its romfs is linked like a PS4 copy's folders (tools/ps4/ps4game.py).
        self.assertEqual(game_folders([game]), [str(Path(game) / "romfs")])

    def test_ps4_copy_is_not_switch(self):
        d = self.root / "CUSA00242"
        (d / "CPKs").mkdir(parents=True)
        self.assertIsNone(self.run_switch(str(d))[0])

    def test_switch_with_update(self):
        found, out = self.run_switch(self.switch(), update=str(self.root))
        self.assertFalse(found)
        self.assertIn("wrong-input update A Switch copy has no separate update", out)

    def test_not_an_nso(self):
        found, out = self.run_switch(self.switch(magic=b"NCA3"))
        self.assertFalse(found)
        self.assertIn("is not a Switch program", out)

    def test_no_romfs(self):
        found, out = self.run_switch(self.switch(romfs=False))
        self.assertFalse(found)
        self.assertIn("No romfs/CPKs", out)

    def test_older_than_277(self):
        found, out = self.run_switch(self.switch(last_patch=False))
        self.assertFalse(found)
        self.assertIn("older than game version 2.7.7", out)

    def test_no_english(self):
        found, out = self.run_switch(self.switch(langs=("frFR",)))
        self.assertFalse(found)
        self.assertIn("no English (enUS)", out)


class NupCopyTest(unittest.TestCase):
    """A Switch copy kept as a .nup (release.py unpack_nup): unpacked into the data folder,
    then checked as an extracted folder."""

    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)

    def nup(self, update=True, name="game.nup"):
        import nup
        import test_nup
        base = {"exefs/main": b"NSO0" + bytes(60), "romfs/CPKs/enUS_Common.cpk": b"en",
                "romfs/CPKs/Common.cpk": b"c"}
        packages = [(nup.BASE, test_nup.TITLE, 0, base)]
        if update:
            packages.append((nup.UPDATE, test_nup.TITLE | 0x800, 655360,
                             {"exefs/main": b"NSO0" + b"\x01" * 60, "romfs/CPKs/enUS_Common.cpk": b"en",
                              "romfs/CPKs/Common.cpk": b"c2", "romfs/Update/CPKs/Patch2_7_7.cpk": b"p"}))
        path = self.root / name
        test_nup.pack(str(path), packages)
        return str(path)

    def prepare_copy(self, game, update=None):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            try:
                self.assertTrue(release.is_nup(game))
                folder = release.unpack_nup(game, self.root / "data")
                return release.switch_copy(folder, update), out.getvalue()
            except release.Stop:
                return False, out.getvalue()

    def test_nup_with_its_update(self):
        found, out = self.prepare_copy(self.nup())
        self.assertTrue(found, out)
        self.assertTrue(found.startswith(str(self.root / "data" / release.NUP_FOLDER)))
        self.assertEqual((Path(found) / "romfs" / "CPKs" / "Common.cpk").read_bytes(), b"c2")
        self.assertIn("Your .nup: base 01001B300B9BE000 v0, update 01001B300B9BE800 v655360", out)

    def test_nup_without_the_update(self):
        found, out = self.prepare_copy(self.nup(update=False))
        self.assertFalse(found)
        self.assertIn("wrong-input game", out)
        self.assertIn("older than game version 2.7.7", out)

    def test_another_nup_replaces_the_last(self):
        first, _ = self.prepare_copy(self.nup(update=False, name="old.nup"))
        folders = list((self.root / "data" / release.NUP_FOLDER).iterdir())
        found, _ = self.prepare_copy(self.nup())
        self.assertTrue(found)
        self.assertEqual(list((self.root / "data" / release.NUP_FOLDER).iterdir()), [Path(found)])
        self.assertNotEqual(folders, [Path(found)])

    def test_not_a_nup(self):
        d = self.root / "folder"
        d.mkdir()
        self.assertFalse(release.is_nup(str(d)))
        f = self.root / "game.xci"
        f.write_bytes(b"HEAD" + bytes(100))
        self.assertFalse(release.is_nup(str(f)))


if __name__ == "__main__":
    unittest.main()

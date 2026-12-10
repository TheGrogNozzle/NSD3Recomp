# SPDX-License-Identifier: GPL-3.0-or-later
"""A PS4 copy kept as a ZArchive (.zar, as shadPS4 runs it; issue #50): tools/ps4/zar.py's
reader, and the setup's checks (tools/release.py copy_folders and check, tools/ps4/ps4pack.py
game_folders and read_sfo, tools/ps4/ps4game.py, tools/stage_desktop_metadata.py) on small
made-up archives: no game data. Needs zstd (Python 3.14, or the zstandard package).

    cd tools && python3 -m unittest test_ps4_zar

The game's own reader (src/host/zar.cpp) is checked against the same archives by
tools/test_zar.cpp."""
import contextlib
import io
import os
from pathlib import Path
import random
import subprocess
import sys
import tempfile
import types
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / "ps4"))
sys.path.insert(0, str(HERE / "port10"))
import release  # noqa: E402
import zar  # noqa: E402
from ps4pack import game_folders, read_sfo  # noqa: E402
from test_ps4_folders import archive_header, sfo  # noqa: E402


def game_files(category="gd", version="01.00", title="CUSA00242", update=False, last_patch=True, langs=("enUS",)):
    """A made-up PS4 game's files, as a dump holds them: {path inside it: bytes}."""
    files = {"eboot.bin": b"not a program", "CPKs/Common.cpk": b"common"}
    for lang in langs:
        files[f"CPKs/{lang}_Common.cpk"] = lang.encode()
    if update:
        # The 2.7.7 patch must at least start like an archive (a CPK header), as setup checks.
        files["Update/CPKs/" + ("Patch2_7_7.cpk" if last_patch else "Patch2_7_5.cpk")] = archive_header()
    if category:
        files["sce_sys/param.sfo"] = sfo({"APP_VER": version, "CATEGORY": category, "TITLE_ID": title})
    return files


@unittest.skipUnless(zar.has_zstd(), "zstd: Python 3.14 or the zstandard package")
class ZarReaderTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.addCleanup(zar.close_all)
        self.root = Path(scratch.name)

    def test_reads_back_what_was_written(self):
        rng = random.Random(50)
        files = {
            "CPKs/Act1.cpk": bytes(rng.getrandbits(8) for _ in range(200_000)),   # blocks kept as they are
            "CPKs/Common.cpk": b"abc" * 70_000,                                    # blocks that shrink
            "CPKs/empty.cpk": b"",
            "sce_sys/param.sfo": b"x" * 10,
            "L" * 200 + ".txt": b"a long name",
        }
        path = self.root / "CUSA00242.zar"
        zar.write(str(path), files)
        self.assertTrue(zar.is_zar(path))
        self.assertEqual(sorted(zar.listdir(path), key=str.lower), sorted(["CPKs", "sce_sys", "L" * 200 + ".txt"],
                                                                          key=str.lower))
        self.assertTrue(zar.isdir(path / "CPKs") and zar.isdir(path / "cpks"))
        self.assertFalse(zar.exists(path / "CPKs" / "nope.cpk"))
        for name, data in files.items():
            inside = path / name
            self.assertTrue(zar.isfile(inside), name)
            self.assertEqual(zar.getsize(inside), len(data))
            with zar.open_file(inside) as f:
                self.assertEqual(f.read(), data, name)
                for at in (0, 1, 65535, 65536, 70000, len(data) // 2, len(data)):
                    f.seek(at)
                    self.assertEqual(f.read(70_000), data[at:at + 70_000], (name, at))
        # Either slash after the archive's name, and any case inside it.
        self.assertEqual(zar.getsize(str(path) + "\\cpks\\ACT1.CPK"), 200_000)

    def test_not_a_zar(self):
        bad = self.root / "bad.zar"
        bad.write_bytes(b"\0" * 1000)
        with self.assertRaises(zar.ZarError):
            zar.archive(str(bad))
        self.assertFalse(zar.isdir(bad / "CPKs"))
        cut = self.root / "cut.zar"
        zar.write(str(cut), {"a": b"a"})
        cut.write_bytes(cut.read_bytes()[100:])
        with self.assertRaises(zar.ZarError):
            zar.archive(str(cut))

    def test_plain_paths_untouched(self):
        d = self.root / "plain.zarx"
        d.mkdir()
        (d / "a").write_bytes(b"1")
        self.assertIsNone(zar.split(d / "a"))
        self.assertEqual(zar.listdir(d), ["a"])
        with zar.open_file(d / "a") as f:
            self.assertEqual(f.read(), b"1")

    def test_cpk_reader_opens_through_a_zar(self):
        import cpk
        path = self.root / "g.zar"
        zar.write(str(path), {"CPKs/x.cpk": b"\xd4\xc3\xb2\xa1" + bytes(100)})
        with cpk._open(str(path / "CPKs" / "x.cpk")) as f:
            self.assertEqual(f.read(4), b"\xd4\xc3\xb2\xa1")


@unittest.skipUnless(zar.has_zstd(), "zstd: Python 3.14 or the zstandard package")
class ZarCopyTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.addCleanup(zar.close_all)
        self.root = Path(scratch.name)

    def archive(self, name, **kw):
        path = self.root / name
        zar.write(str(path), game_files(**kw))
        return str(path)

    def folder(self, name, **kw):
        d = self.root / name
        for rel, data in game_files(**kw).items():
            (d / rel).parent.mkdir(parents=True, exist_ok=True)
            (d / rel).write_bytes(data)
        return str(d)

    def run_copy(self, game, update=None):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            try:
                return release.copy_folders(game, update), out.getvalue()
            except release.Stop:
                return None, out.getvalue()

    def test_read_sfo(self):
        game = self.archive("CUSA00242.zar")
        self.assertEqual(read_sfo(game)["CATEGORY"], "gd")

    def test_update_beside_as_zar(self):
        for suffix in ("-patch", "-UPDATE"):
            with self.subTest(suffix=suffix):
                zar.close_all()   # Windows deletes no open file
                for f in self.root.iterdir():
                    f.unlink()
                game = self.archive("CUSA00242.zar")
                upd = self.archive(f"CUSA00242{suffix}.zar", category="gp", version="01.47", update=True)
                self.assertEqual(game_folders([game]), [game, upd])
                found, out = self.run_copy(game)
                self.assertEqual(found, [game, upd], out)
                self.assertIn("Your copy: CUSA00242", out)

    def test_update_beside_as_folder(self):
        game = self.archive("CUSA00242.zar")
        upd = self.folder("CUSA00242-patch", category="gp", version="01.47", update=True)
        self.assertEqual(self.run_copy(game)[0], [game, upd])

    def test_folder_game_zar_update_beside(self):
        game = self.folder("CUSA00242")
        upd = self.archive("CUSA00242-patch.zar", category="gp", version="01.47", update=True)
        self.assertEqual(self.run_copy(game)[0], [game, upd])

    def test_update_chosen_as_zar(self):
        game = self.archive("CUSA00433.zar", title="CUSA00433")
        upd = self.archive("elsewhere.zar", category="gp", version="01.47", title="CUSA00433", update=True)
        self.assertEqual(self.run_copy(game, upd)[0], [game, upd])

    def test_merged_zar(self):
        game = self.archive("CUSA00242.zar", update=True)
        self.assertEqual(self.run_copy(game)[0], [game])

    def test_merged_zar_with_patch_metadata(self):
        # The update copied over the game before packing: the patch's param.sfo (gp) over the
        # game's, with the base archives still there (PR 51).
        files = game_files(category="gp", version="01.47", update=True)
        for name in ("Common", "CoreCommon", "Act1", "Act2", "Act3", "Act4", "Act5"):
            files[f"CPKs/{name}.cpk"] = archive_header()
        game = str(self.root / "CUSA00242.zar")
        zar.write(game, files)
        found, out = self.run_copy(game)
        self.assertEqual(found, [game], out)

    def test_patch_zar_alone_is_not_a_game(self):
        upd = self.archive("CUSA00242-patch.zar", category="gp", version="01.47", update=True)
        found, out = self.run_copy(upd)
        self.assertIsNone(found)
        self.assertIn("wrong-input game", out)

    def test_parent_folder_of_zars(self):
        game = self.archive("CUSA00242.zar")
        upd = self.archive("CUSA00242-patch.zar", category="gp", version="01.47", update=True)
        self.assertEqual(self.run_copy(str(self.root))[0], [game, upd])

    def test_existing_checks_still_apply(self):
        game = self.archive("CUSA00242.zar")
        found, out = self.run_copy(game)
        self.assertIsNone(found)
        self.assertIn("wrong-input update Your copy has no update", out)
        zar.close_all()   # Windows deletes no open file
        for f in self.root.iterdir():
            f.unlink()
        game = self.archive("CUSA00242.zar")
        self.archive("CUSA00242-patch.zar", category="gp", version="01.40", update=True, last_patch=False)
        found, out = self.run_copy(game)
        self.assertIsNone(found)
        self.assertIn("needs a readable Patch2_7_7.cpk", out)
        upd = self.archive("other.zar", category="gp", title="CUSA99999", update=True)
        found, out = self.run_copy(game, upd)
        self.assertIsNone(found)
        self.assertIn("is the update for CUSA99999", out)
        found, out = self.run_copy(upd)
        self.assertIsNone(found)
        self.assertIn("wrong-input game", out)
        self.assertIn("base game archives", out)
        found, out = self.run_copy(self.archive("fr.zar", update=True, langs=("frFR",)))
        self.assertIsNone(found)
        self.assertIn("no English, Brazilian Portuguese or Russian archives (enUS, enGB, ptBR or ruRU)", out)

    def run_check(self, game, expect="ps4"):
        args = types.SimpleNamespace(data=str(self.root / "data"), game=game, update=None, expect=expect)
        with contextlib.redirect_stdout(io.StringIO()) as out:
            try:
                release.check(args)
            except release.Stop:
                pass
        return out.getvalue()

    def test_check_window(self):
        game = self.archive("CUSA00242.zar", update=True)
        release.check_space = lambda *a: None   # the space check is not what is tested here
        self.assertIn("ok A PS4 copy (CUSA00242) with the 2.7.7 update", self.run_check(game))
        self.assertIn("wrong-input game", self.run_check(game, expect="switch"))
        bad = self.root / "bad.zar"
        bad.write_bytes(b"\0" * 1000)
        self.assertIn("is not a ZArchive", self.run_check(str(bad)))

    def test_ps4game_lists_the_archives_in_the_zar(self):
        game = self.archive("CUSA00242.zar")
        upd = self.archive("CUSA00242-patch.zar", category="gp", version="01.47", update=True)
        out = self.root / "work" / "game"
        subprocess.run([sys.executable, str(HERE / "ps4" / "ps4game.py"), "--ps4", game, "--out", str(out)],
                       check=True, capture_output=True)
        lines = [line.split("\t") for line in (out / "ps4game-files.txt").read_text().splitlines()
                 if not line.startswith("#")]
        listed = dict(lines)
        # The update's copy of an archive wins, as with folders.
        self.assertEqual(listed["romfs/CPKs/Common.cpk"], os.path.join(upd, "CPKs", "Common.cpk"))
        self.assertEqual(listed["romfs/Update/CPKs/Patch2_7_7.cpk"], os.path.join(upd, "Update", "CPKs", "Patch2_7_7.cpk"))
        self.assertTrue((out / "romfs" / "CPKs").is_dir())
        for _, src in lines:
            self.assertTrue(zar.isfile(src), src)

    def test_metadata_finds_the_archives(self):
        import stage_desktop_metadata as sdm
        game = Path(self.archive("CUSA00242.zar", update=True))
        names = [p.name for p in sdm.files(game / "CPKs", "*.cpk")]
        self.assertEqual(names, ["Common.cpk", "enUS_Common.cpk"])
        self.assertEqual([p.name for p in sdm.locale_archives([game], "enUS")], ["enUS_Common.cpk"])
        self.assertEqual([p.name for p in sdm.archives([game])], ["Common.cpk", "Patch2_7_7.cpk"])


if __name__ == "__main__":
    unittest.main()

# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a stand-alone host entry point and check the desktop save isolation gate."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class DesktopHostTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("c++"), "C++ compiler unavailable")
    def test_save_isolation(self):
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            game = root / "game"
            (game / "romfs").mkdir(parents=True)
            (game / "romfs/test.txt").write_text("synthetic directory placeholder")
            save, binary = root / "save", root / "host-test"
            subprocess.run(["c++", "-std=c++17", "-DD3_NO_SWITCH",
                            f'-DD3_DEFAULT_GAME_DIR="{game}"', f'-DD3_DEFAULT_SAVE_DIR="{save}"',
                            ROOT / "src/host/main.cpp", "-o", binary], check=True)
            env = {k: v for k, v in os.environ.items() if k not in {"D3_GAME_DIR", "D3_SAVE_DIR"}}

            def run(**overrides):
                return subprocess.run([binary], env=env | overrides, capture_output=True, text=True)

            self.assertEqual(run().returncode, 0)
            self.assertEqual((save / ".desktop-save-v1").read_text(), "NSD3Recomp Desktop Save v1\n")
            self.assertEqual(run().returncode, 0)
            existing = root / "existing"
            existing.mkdir()
            (existing / "saved-hero.dat").write_text("do not touch")
            refused = run(D3_SAVE_DIR=str(existing))
            self.assertEqual(refused.returncode, 1)
            self.assertIn("will not open", refused.stderr)
            self.assertEqual((existing / "saved-hero.dat").read_text(), "do not touch")
            self.assertFalse((existing / ".desktop-save-v1").exists())
            (game / "exefs").mkdir()
            (game / "exefs/main").touch()
            self.assertIn("not a Switch game root", run().stderr)


if __name__ == "__main__":
    unittest.main()

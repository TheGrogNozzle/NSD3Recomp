# SPDX-License-Identifier: GPL-3.0-or-later
"""Test the no-Switch PS4 pack marker contract at configure and launch."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
MARK = b"#pack\tno-switch"
BAD = (None, b"#no-switch-part\tmodels\n", b"#pack\\tno-switch\n",
       b"#pack no-switch\n", MARK + b" \n", b"extra " + MARK, MARK + b"\r",
       MARK + b";other\n", MARK + b"\0\n")
GOOD = (MARK, b"# Format\n" + MARK + b"\n#no-switch-part\tmodels\n",
        b"# Format\r\n" + MARK + b"\r\n")


class DesktopPackTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.save = self.root / "save"
        self.pack = self.root / "pack"
        self.pack.mkdir()
        self.env = {k: v for k, v in os.environ.items() if k not in {"D3_GAME_DIR", "D3_SNO_DIR", "D3_SAVE_DIR"}}

    def marker(self, contents, pack=None):
        path = (pack or self.pack) / "ps4pack.txt"
        if contents is None:
            path.unlink(missing_ok=True)
        else:
            path.write_bytes(contents)

    @unittest.skipUnless(shutil.which("cmake"), "CMake unavailable")
    def test_configure(self):
        source = self.root / "source"
        source.mkdir()
        (source / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.24)\nproject(Pack NONE)\nfind_package(Python3 REQUIRED COMPONENTS Interpreter)\n'
            f'include("{ROOT}/cmake/DesktopPack.cmake")\n')

        def configure(*settings, **env):
            with tempfile.TemporaryDirectory(dir=self.root) as build:
                return subprocess.run(["cmake", "-S", source, "-B", build,
                                       f"-DD3_SAVE_DIR={self.save}", "-DD3_MOD_LOOSE_FILES=1",
                                       *settings], env=self.env | env, capture_output=True, text=True)

        for marker in BAD + GOOD:
            with self.subTest(marker=marker):
                self.marker(marker)
                for settings, env in (([f"-DD3_SNO_DIR={self.pack}"], {}),
                                      (["-DD3_PS4_PACK=Fonts"], {"D3_SNO_DIR": str(self.pack)})):
                    result = configure(*settings, **env)
                    self.assertEqual(result.returncode == 0, marker in GOOD, result.stderr)
        self.marker(GOOD[0])
        self.assertNotEqual(configure(f"-DD3_SNO_DIR={self.pack}", D3_SNO_DIR=str(self.root)).returncode, 0)
        self.assertNotEqual(configure(f"-DD3_SNO_DIR={self.pack}", "-DD3_MOD_LOOSE_FILES=0").returncode, 0)
        self.assertNotEqual(configure("-DD3_PS4_PACK=Fonts").returncode, 0)
        (self.save / "loose").mkdir(parents=True)
        self.marker(GOOD[0], self.save / "loose")
        self.assertEqual(configure("-DD3_PS4_PACK=Fonts").returncode, 0)

    @unittest.skipUnless(shutil.which("c++"), "C++ compiler unavailable")
    def test_launch_rechecks_marker(self):
        game = self.root / "game"
        (game / "romfs").mkdir(parents=True)
        (game / "romfs/synthetic").touch()
        binary = self.root / "host"
        subprocess.run(["c++", "-std=c++17", "-DD3_NO_SWITCH",
                        f'-DD3_DEFAULT_GAME_DIR="{game}"', f'-DD3_DEFAULT_SAVE_DIR="{self.save}"',
                        f'-DD3_DEFAULT_SNO_DIR="{self.pack}"', ROOT / "src/host/main.cpp",
                        "-o", binary], check=True)

        def run(**env):
            return subprocess.run([binary], env=self.env | env, capture_output=True, text=True)

        for marker in BAD + GOOD:
            with self.subTest(marker=marker):
                self.marker(marker)
                result = run()
                self.assertEqual(result.returncode == 0, marker in GOOD, result.stderr)
                self.assertEqual(self.save.exists(), marker in GOOD)
        override = self.root / "override"
        override.mkdir()
        self.assertNotEqual(run(D3_SNO_DIR=str(override)).returncode, 0)
        self.marker(GOOD[1], override)
        self.marker(None)
        self.assertEqual(run(D3_SNO_DIR=str(override)).returncode, 0)


if __name__ == "__main__":
    unittest.main()

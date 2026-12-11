# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the CMake profile gate without private inputs or a game build."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(shutil.which("cmake"), "CMake unavailable")
class DesktopManifestTest(unittest.TestCase):
    def test_profile_requires_exact_verified_inventory_and_no_elf(self):
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            src = root / "project"
            src.mkdir()
            cmake = ROOT / "cmake/Decomp.cmake"
            (src / "CMakeLists.txt").write_text(
                f'cmake_minimum_required(VERSION 3.24)\nproject(Profile NONE)\ninclude("{cmake}")\n')
            decomp = root / "decomp"
            game_data = decomp / "src/X/Common/generated-game-data"
            protobuf = decomp / "src/X/Common/Protobuf"
            game_data.mkdir(parents=True)
            protobuf.mkdir()
            config = decomp / "config"
            config.mkdir()
            (config / "local_game_data.json").write_text(json.dumps({
                "includes": {"desktop.inc": None, "issuer_mapping.inc": None},
                "descriptors": {"Example": None, "Settings": None},
            }))
            manifest = game_data / ".desktop-v1"
            files = [game_data / "desktop.inc", protobuf / "Example.pb.cc", protobuf / "Example.pb.h"]
            signature = {}
            for file in files:
                file.write_text("Example\n")
                signature[file.relative_to(decomp).as_posix()] = hashlib.sha256(file.read_bytes()).hexdigest()

            def configure(phase, offline):
                return subprocess.run(["cmake", "-S", src, "-B", root / phase,
                                       f"-DD3_DECOMP_DIR={decomp}", f"-DD3_NO_SWITCH={offline}"],
                                      text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

            self.assertIn("requires the complete desktop v1 bootstrap", configure("unmarked", "ON").stdout)
            manifest.write_text(json.dumps({"profile": "desktop-v1", "files": signature}))
            good = configure("valid", "ON")
            self.assertEqual(good.returncode, 0, good.stdout)
            self.assertIn("Desktop-generated inputs require", configure("wrong-profile", "OFF").stdout)
            # The console's formats keep every family and add the save upgrade tables.
            manifest.write_text(json.dumps({"profile": "desktop-v1", "formats": "console", "files": signature}))
            self.assertIn("Incomplete desktop bootstrap profile", configure("console-partial", "ON").stdout)
            console = dict(signature)
            for file in (protobuf / "Settings.pb.cc", protobuf / "Settings.pb.h", game_data / "save_upgrade.inc"):
                file.write_text("Example\n")
                console[file.relative_to(decomp).as_posix()] = hashlib.sha256(file.read_bytes()).hexdigest()
            manifest.write_text(json.dumps({"profile": "desktop-v1", "formats": "console", "files": console}))
            good = configure("console", "ON")
            self.assertEqual(good.returncode, 0, good.stdout)
            self.assertIn("formats: console", good.stdout)
            manifest.write_text(json.dumps({"profile": "desktop-v1", "formats": "other", "files": console}))
            self.assertIn("Unrecognized desktop bootstrap formats", configure("bad-formats", "ON").stdout)
            manifest.write_text(json.dumps({"profile": "desktop-v1", "files": signature}))
            files[0].write_text("modified")
            self.assertIn("Desktop bootstrap output changed", configure("wrong-hash", "ON").stdout)
            elf = decomp / "data/2.7.7/main.elf"
            elf.parent.mkdir(parents=True)
            elf.touch()
            self.assertIn("without main.elf", configure("elf-present", "ON").stdout)


if __name__ == "__main__":
    unittest.main()

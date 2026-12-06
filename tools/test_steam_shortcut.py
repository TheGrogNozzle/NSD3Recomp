# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for tools/steam_shortcut.py. Run from tools/: python3 -m unittest test_steam_shortcut

Every picture here is made up by the test; no game file is used."""
import contextlib
import io
import json
import os
import pathlib
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import steam_shortcut as ss  # noqa: E402


def picture(w, h, alpha=255):
    px = bytearray()
    for y in range(h):
        for x in range(w):
            px += bytes((x * 255 // max(1, w - 1), y * 255 // max(1, h - 1), 90, alpha))
    return ss.png_write(w, h, px)


class Tests(unittest.TestCase):
    def test_png_round_trip_and_scale(self):
        w, h, px = ss.png_read(picture(40, 30))
        self.assertEqual((w, h, len(px)), (40, 30, 40 * 30 * 4))
        img = ss.Image(w, h, px).cover(20, 30)
        self.assertEqual((img.w, img.h), (20, 30))
        w2, h2, _ = ss.png_read(img.png())
        self.assertEqual((w2, h2), (20, 30))

    def test_binary_vdf_round_trip(self):
        node = {"0": {"appid": -5, "AppName": "Ä game", "tags": {"0": "x"}, "big": ("u64", 1 << 40)}}
        data = ss.bvdf_write(node)
        self.assertEqual(ss.bvdf_read(data + b"\x08")[0], node)

    def test_appid_is_marked_non_steam(self):
        appid = ss.shortcut_appid('"C:\\Games\\NSD3Recomp\\NSD3Recomp.exe"', ss.NAME)
        self.assertTrue(appid & 0x80000000)

    def test_adds_then_updates_one_entry(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = pathlib.Path(tmp)
            sce = root / "copy" / "CUSA00242" / "sce_sys"
            sce.mkdir(parents=True)
            (sce / "pic1.png").write_bytes(picture(192, 108))
            (sce / "icon0.png").write_bytes(picture(64, 64, 200))
            release = root / "release"
            (release / "recompdata").mkdir(parents=True)
            exe = release / "NSD3Recomp.sh"
            exe.write_text("#!/bin/sh\n")
            (release / "recompdata" / "built.txt").write_text(
                json.dumps({"release": "test", "copy": [str(root / "copy" / "CUSA00242")]}))
            steam = root / "Steam"
            config = steam / "userdata" / "42" / "config"
            config.mkdir(parents=True)
            other = {"0": {"appid": -7, "AppName": "Other", "Exe": '"/other"', "tags": {"0": "fav"}}}
            (config / "shortcuts.vdf").write_bytes(b"\x00shortcuts\x00" + ss.bvdf_write(other) + b"\x08\x08")
            args = ["--exe", str(exe), "--steam", str(steam), "--launch-options", "--set fps_cap=120"]
            with mock.patch.object(ss, "steam_running", return_value=True), contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(ss.main(args), 3)
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(ss.main(args + ["--force"]), 0)
                self.assertEqual(ss.main(args + ["--force"]), 0)
            root_node, _ = ss.bvdf_read((config / "shortcuts.vdf").read_bytes())
            entries = root_node["shortcuts"]
            self.assertEqual(len(entries), 2)
            self.assertEqual(entries["0"], other["0"])
            ours = entries["1"]
            self.assertEqual(ours["Exe"], '"%s"' % exe)
            self.assertEqual(ours["LaunchOptions"], "--set fps_cap=120")
            appid = ours["appid"] & 0xFFFFFFFF
            grid = config / "grid"
            for name in ("%dp.png", "%d.png", "%d_hero.png", "%d_icon.png"):
                self.assertTrue((grid / (name % appid)).is_file(), name)
            self.assertEqual(ss.png_read((grid / ("%dp.png" % appid)).read_bytes())[:2], (600, 900))
            self.assertEqual(ss.png_read((grid / ("%d_hero.png" % appid)).read_bytes())[:2], (1920, 620))
            self.assertTrue((config / "shortcuts.vdf.bak").is_file())


if __name__ == "__main__":
    unittest.main()

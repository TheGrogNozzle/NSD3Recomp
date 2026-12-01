# SPDX-License-Identifier: GPL-3.0-or-later
import io
import struct
import unittest
import zlib
from stage_desktop_metadata import PlainCPK, ProtectedSector, canonical_name, wanted


def mock_sector(data, protected=False):
    payload = zlib.compress(data)
    sector = PlainCPK.__new__(PlainCPK)
    sector.hsize, sector.css, sector.ncomp, sector.dsize = 0, 128, 1, len(data)
    sector.c2off, sector.cache = lambda _: 0, {}
    size = len(payload) | (0x8000 if protected else 0)
    sector.f = io.BytesIO(struct.pack("<HHH", len(data), 0, size) + payload)
    return sector


class DesktopMetadataTest(unittest.TestCase):
    def test_plain_and_protected_sector(self):
        self.assertEqual(mock_sector(b"example").comp_sector(0), b"example")
        protected = mock_sector(b"example", protected=True)
        with self.assertRaises(ProtectedSector):
            protected.comp_sector(0)
        self.assertEqual(protected.cache, {})

    def test_name_filter(self):
        self.assertEqual(wanted(canonical_name(r"UI\GameHUDPC.ui")), "ui/gamehudpc.ui")
        self.assertEqual(wanted(canonical_name(r"GameBalance\Hero.gam")), "gamebalance/hero.gam")
        self.assertIsNone(wanted(canonical_name(r"..\CoreTOC.dat")))
        self.assertIsNone(wanted(canonical_name("eboot.bin")))


if __name__ == "__main__":
    unittest.main()

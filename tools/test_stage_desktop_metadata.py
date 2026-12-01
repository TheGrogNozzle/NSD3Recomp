# SPDX-License-Identifier: GPL-3.0-or-later
import io
import struct
import unittest
import zlib
from stage_desktop_metadata import MetadataCPK, canonical_name, wanted


def packet(data, obfuscated=False):
    payload = zlib.compress(data)
    if obfuscated:
        # Encode from plaintext independently of decxor: the next key byte
        # depends on the original zlib byte, not the encoded byte.
        key = bytearray.fromhex("61d7113ce5e83a87")
        encoded = bytearray()
        for byte in payload:
            encoded.append(byte ^ key[0])
            key = key[1:] + bytes([encoded[-1]])
        payload = encoded
    size = len(payload) | (0x8000 if obfuscated else 0)
    return struct.pack("<HHH", len(data), 0, size) + payload


def mock_sector(packets, length):
    sector = MetadataCPK.__new__(MetadataCPK)
    sector.hsize, sector.css, sector.ncomp, sector.dsize = 0, 128, 1, length
    sector.c2off, sector.cache = lambda _: 0, {}
    sector.f = io.BytesIO(packets)
    return sector


class DesktopMetadataTest(unittest.TestCase):
    def test_mixed_plain_and_obfuscated_packets(self):
        a, b, c = b"plain", b"long enough to rotate the full key", b"fresh key"
        packets = packet(a) + packet(b, True) + packet(c, True)
        self.assertEqual(mock_sector(packets, len(a+b+c)).comp_sector(0), a+b+c)

    def test_truncated_obfuscated_packet_is_rejected(self):
        sector = mock_sector(packet(b"example", True)[:-1], 7)
        with self.assertRaisesRegex(ValueError, "invalid CPK chunk length"):
            sector.comp_sector(0)
        self.assertEqual(sector.cache, {})

    def test_name_filter(self):
        self.assertEqual(wanted(canonical_name(r"UI\GameHUDPC.ui")), "ui/gamehudpc.ui")
        self.assertEqual(wanted(canonical_name(r"GameBalance\Hero.gam")), "gamebalance/hero.gam")
        self.assertIsNone(wanted(canonical_name(r"..\CoreTOC.dat")))
        self.assertIsNone(wanted(canonical_name("eboot.bin")))


if __name__ == "__main__":
    unittest.main()

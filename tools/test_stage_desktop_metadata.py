# SPDX-License-Identifier: GPL-3.0-or-later
import io
import struct
import unittest
import zlib
import hashlib
import tempfile
from pathlib import Path
import stage_desktop_metadata as sdm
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



class FontColorsTest(unittest.TestCase):
    # Synthetic colours only: 40 entries whose alpha is 0xff.
    TABLE = b"".join(bytes([i, 255 - i, i * 3 % 256, 0xff]) for i in range(40))

    def setUp(self):
        self.saved = sdm.FONT_COLORS_SHA256
        sdm.FONT_COLORS_SHA256 = hashlib.sha256(self.TABLE).hexdigest()

    def tearDown(self):
        sdm.FONT_COLORS_SHA256 = self.saved

    def test_found_at_any_offset_among_padding(self):
        for lead in (0, 1, 2, 3, 4, 7):
            data = b"\xff" * 300 + b"x" * lead + self.TABLE + b"\xff" * 200
            self.assertEqual(sdm.find_font_colors(data), self.TABLE)

    def test_absent_or_altered_table(self):
        self.assertIsNone(sdm.find_font_colors(b"\xff" * 1000))
        altered = bytearray(self.TABLE)
        altered[5] ^= 1
        self.assertIsNone(sdm.find_font_colors(bytes(altered)))

    def test_update_eboot_wins_and_base_alone_has_none(self):
        with tempfile.TemporaryDirectory() as d:
            base, patch = Path(d, "game"), Path(d, "game-patch")
            base.mkdir(), patch.mkdir()
            (base / "eboot.bin").write_bytes(b"\0" * 64)
            self.assertEqual(sdm.font_colors([base, patch]), (None, None))
            (patch / "eboot.bin").write_bytes(b"\0" * 64 + self.TABLE)
            table, source = sdm.font_colors([base, patch])
            self.assertEqual((table, source), (self.TABLE, patch / "eboot.bin"))
            # An update kept inside the game folder.
            (patch / "eboot.bin").unlink()
            (base / "Update").mkdir()
            (base / "Update" / "eboot.bin").write_bytes(self.TABLE)
            self.assertEqual(sdm.font_colors([base])[0], self.TABLE)


if __name__ == "__main__":
    unittest.main()


class ErrorSoundsTest(unittest.TestCase):
    # Synthetic tags only.
    TABLE = struct.pack("<196I", *[0xffffffff if i % 4 else 0x10000 + i for i in range(196)])

    def setUp(self):
        self.saved = sdm.ERROR_SOUNDS_SHA256
        sdm.ERROR_SOUNDS_SHA256 = hashlib.sha256(self.TABLE).hexdigest()

    def tearDown(self):
        sdm.ERROR_SOUNDS_SHA256 = self.saved

    def test_found_among_look_alikes(self):
        for lead in (0, 1, 3, 8):
            data = b"\xff" * 2000 + b"\0" * 4000 + b"z" * lead + self.TABLE + b"\xff" * 900
            self.assertEqual(sdm.find_error_sounds(data), self.TABLE)

    def test_absent_or_altered(self):
        self.assertIsNone(sdm.find_error_sounds(b"\xff" * 4000 + b"\0" * 4000))
        altered = bytearray(self.TABLE)
        altered[0] ^= 1
        self.assertIsNone(sdm.find_error_sounds(bytes(altered)))

    def test_staged_beside_the_colours(self):
        with tempfile.TemporaryDirectory() as d:
            patch = Path(d, "game-patch")
            patch.mkdir()
            (patch / "eboot.bin").write_bytes(b"\0" * 64 + self.TABLE)
            self.assertEqual(sdm.error_sounds([Path(d, "game"), patch]), (self.TABLE, patch / "eboot.bin"))


class ActorParticlesTest(unittest.TestCase):
    # Synthetic rows only.
    TABLE = b"".join(struct.pack("<iiiI", 300 + i, -1 if i % 2 else i, -1 if i % 3 else 40 + i,
                                 0xffffffff if i % 3 == 0 else 0x1000 + i) for i in range(51))

    def setUp(self):
        self.saved = sdm.ACTOR_PARTICLES_SHA256
        sdm.ACTOR_PARTICLES_SHA256 = hashlib.sha256(self.TABLE).hexdigest()

    def tearDown(self):
        sdm.ACTOR_PARTICLES_SHA256 = self.saved

    def test_found_among_look_alikes(self):
        for lead in (0, 2, 5, 16):
            data = b"\0" * 3000 + b"\xff" * 3000 + b"q" * lead + self.TABLE + b"\0" * 100
            self.assertEqual(sdm.find_actor_particles(data), self.TABLE)

    def test_absent(self):
        self.assertIsNone(sdm.find_actor_particles(b"\0" * 5000 + b"\xff" * 5000))
        self.assertIsNone(sdm.find_actor_particles(self.TABLE[:-16]))



class ConsoleFormatsTest(unittest.TestCase):
    """Synthetic descriptors and attribute tables stand in for the pinned ones."""
    DESCRIPTOR = b"\x0a\x0bThing.proto\x12\x02T1" + b"rest of a descriptor"
    TABLE = struct.pack("<6i", 0, 100, 80, 57, 502, 170)

    def pins(self):
        from unittest.mock import patch
        return (patch.object(sdm, "CONSOLE_DESCRIPTORS",
                             {"Thing": (len(self.DESCRIPTOR), hashlib.sha256(self.DESCRIPTOR).hexdigest())}),
                patch.object(sdm, "CONSOLE_ATTRIBUTE_TABLES",
                             {"hero_attribs": (3, hashlib.sha256(self.TABLE).hexdigest())}))

    def test_found_among_look_alikes(self):
        a, b = self.pins()
        decoy = b"\x0a\x0bThing.proto\x12\x02T2" + b"rest of a descriptor"
        data = b"\0" * 7 + decoy + b"\x01\0\0\0" * 3 + self.DESCRIPTOR
        data += b"\0" * (8 - len(data) % 4)     # tables are word-aligned
        data += self.TABLE + b"\xff" * 9
        with a, b:
            found = sdm.find_console_formats(data)
        self.assertEqual(found, {"console-formats/Thing.desc": self.DESCRIPTOR,
                                 "console-formats/hero_attribs.bin": self.TABLE})

    def test_all_or_nothing(self):
        a, b = self.pins()
        with a, b:
            self.assertIsNone(sdm.find_console_formats(b"\0" * 64 + self.DESCRIPTOR))
            self.assertIsNone(sdm.find_console_formats(self.TABLE + b"\0" * 64))

"""Synthetic fixtures only. No original firmware required."""
import unittest
from struct import pack, pack_into
from zlib import crc32

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.unpack import SIZE, crc16, fnv1a, parse


def records(data):
    result = bytearray()
    for offset in range(0, len(data), 32):
        block = data[offset:offset+32]
        result.extend(block)
        result.extend(pack(">H", crc16(block)))
    return result


def fixture():
    header = bytearray(96)
    header[:4] = b"RBL\0"
    header[12:15] = b"app"
    raw = bytes(range(40))
    payload = raw + b"\xff" * 8
    pack_into("<4I", header, 76, crc32(payload), fnv1a(raw), 40, 48)
    pack_into("<I", header, 92, crc32(header[:92]))
    return raw, header, records(payload + b"\xff" * 16)


class ImageTest(unittest.TestCase):
    def setUp(self):
        self.raw, self.header, self.body = fixture()

    def image(self):
        return self.body.ljust(SIZE-102, b"\xff") + records(self.header)

    def test_round_trip(self):
        self.assertEqual(parse(self.image()), (self.raw, self.header))
        self.assertEqual(crc16(b"123456789"), 0xaee7)
        self.assertEqual(fnv1a(b"hello"), 0x4f9f2cab)

    def test_corruption(self):
        for pos, cause in [(2, "CRC16"), (32, "CRC16"), (-1, "CRC16"), (90, "gap")]:
            image = self.image()
            image[pos] ^= 1
            with self.assertRaisesRegex(ValueError, cause):
                parse(image)
        with self.assertRaisesRegex(ValueError, "373"):
            parse(self.image()[:-1])

    def test_inner_checks_survive_valid_record_crcs(self):
        for pos, cause in [(20, "header CRC32"), (76, "payload CRC32"), (80, "FNV-1a"),
                           (88, "invalid lengths")]:
            self.header = fixture()[1]
            self.header[pos] ^= 0x20
            if pos != 20:
                pack_into("<I", self.header, 92, crc32(self.header[:92]))
            with self.assertRaisesRegex(ValueError, cause):
                parse(self.image())


if __name__ == "__main__":
    unittest.main()

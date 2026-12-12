"""Check the module boundaries without vendor inputs or an ARM toolchain."""
import unittest

from modules.layout import LIMIT, MODULES, PARTS, profile, validate_layout
from modules.link import verify
from tools.unpack import BASE


class LayoutTest(unittest.TestCase):
    def test_complete_layout(self):
        validate_layout()
        self.assertEqual((len(MODULES), len(PARTS)), (34, 52))
        self.assertEqual(sum(end - r.start for r, end in PARTS), 1431496)

    def test_selection(self):
        self.assertEqual(profile([]), "stock")
        self.assertEqual(profile(["workers", "uart", "workers"]), "uart-workers")
        with self.assertRaises(ValueError):
            profile(["vocoder"])

    def test_multiple_regions(self):
        original = bytes(LIMIT - BASE)
        changed = bytearray(original)
        count = 0
        for region, end in PARTS:
            if region.module == "workers":
                changed[region.start - BASE] = 1
                changed[end - BASE - 1] = 2
                count += 2
        self.assertGreater(count, 2)
        self.assertEqual(verify(changed, original, {"workers"}), count)
        with self.assertRaisesRegex(ValueError, "workers"):
            verify(changed, original, {"uart"})

    def test_guard_original_bytes(self):
        original = bytes(LIMIT - BASE)
        changed = bytearray(original)
        region = next(r for r, _ in PARTS if r.module == "vocoder")
        changed[region.start - BASE] = 1
        with self.assertRaisesRegex(ValueError, "vocoder"):
            verify(changed, original, {"capture", "uart"})
        with self.assertRaisesRegex(ValueError, "extent"):
            verify(changed[:-1], original, set())

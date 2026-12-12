"""Check the offline dispatch index without requiring the stock image."""
import re
import unittest
from pathlib import Path

from tools.flows import dispatch_ids, symbolic_source


class DispatchTest(unittest.TestCase):
    def test_kernel_service_addresses(self):
        linker = Path(__file__).resolve().parents[1] / "src/kernel/stock.ld"
        entries = re.findall(r"^(\w+) = (0x[0-9a-f]+);", linker.read_text(), re.MULTILINE)
        ids = dispatch_ids()
        for name, address in entries:
            key = "PC_" + name.upper()
            if key in ids:
                self.assertEqual(ids[key], address, key)
        self.assertEqual(ids["PC_TIMER_CONTROL"], "0xa1c48")

    def test_symbolic_cases_and_comparisons(self):
        self.assertIn("case 0x49660:", symbolic_source("src/tasks/radio_controls.c"))
        self.assertIn("entry==0x7f3ec", symbolic_source("src/tasks/task_timers.c"))
        self.assertIn("case 0x12dc:", symbolic_source("src/session/radio_settings.c"))

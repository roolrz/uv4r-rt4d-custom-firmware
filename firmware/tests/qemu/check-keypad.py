"""Check the linked keypad GPIO tables against the measured panel wiring."""

from pathlib import Path
import struct
import subprocess
import sys


elf, image, cross = sys.argv[1:]
symbols = subprocess.check_output([f"{cross}nm", "-S", elf], text=True)
app = Path(image).read_bytes()
app_base = 0x08002800
gpio_a, gpio_b, gpio_f = 0x40020000, 0x40020400, 0x40021400


def gpio_pins(name):
    for line in symbols.splitlines():
        fields = line.split()
        if len(fields) == 4 and fields[3] == name:
            address, size = (int(value, 16) for value in fields[:2])
            start = address - app_base
            return tuple(struct.iter_unpack("<IHxx", app[start:start + size]))
    raise SystemExit(f"Missing GPIO table {name}")


# 0x0801B1BC identifies the row inputs. The connected DM-UV4R reported
# 2, 3, *, 1 for physical 1, 2, 3, * with PB0 in the first column, and
# the same one-column rotation on both other digit rows.
for table, expected in (
    ("keys_row", ((gpio_f, 2), (gpio_a, 0x100), (gpio_a, 0x200), (gpio_b, 0x800))),
    ("keys_col", ((gpio_a, 1), (gpio_a, 2), (gpio_f, 1), (gpio_b, 1))),
):
    actual = gpio_pins(table)
    if actual != expected:
        raise SystemExit(f"{table}: expected panel order {expected}, found {actual}")

print("DM-UV4R keypad: linked GPIO order matches hardware capture")

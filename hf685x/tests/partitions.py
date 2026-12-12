"""Provide synthetic records and a fixed test allocator in temporary copies."""
from pathlib import Path
from struct import pack_into
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.simulate import run


def exercise(elf, original, folder):
    symbols = subprocess.check_output(["arm-none-eabi-nm", elf], text=True)
    addresses = {s[2]: int(s[0], 16) for line in symbols.splitlines()
                 if len(s := line.split()) == 3 and s[1] == "T"}
    data = bytearray(original.read_bytes())
    pack_into("<I", data, 0x15ab18 + 40 - 0x10000, addresses["fixture"])
    for pc, name in [(0xae374, "reserve"), (0xae394, "release"), (0xaf1c4, "grow")]:
        delta = addresses[name] - pc - 8
        if delta % 4 or not 0 <= delta < (1 << 25):
            raise ValueError(pc)
        pack_into("<I", data, pc - 0x10000, 0xea000000 | (delta // 4))
    image = folder / "fixture.bin"
    image.write_bytes(data)
    return run(elf, image)


if __name__ == "__main__":
    harness, stock, port = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        raw = root / "port.bin"
        subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", port, raw], check=True)
        lines = exercise(harness, stock, root)
        if lines != exercise(harness, raw, root):
            raise SystemExit("partition traces differ")
        print(*lines, sep="\n")

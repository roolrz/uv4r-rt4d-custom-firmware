"""Replace only the edges of the worker subsystem in private QEMU copies."""
from pathlib import Path
from struct import pack_into
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.simulate import run


def exercise(elf, image, folder):
    symbols = subprocess.check_output(["arm-none-eabi-nm", elf], text=True)
    addresses = {s[2]: int(s[0], 16) for line in symbols.splitlines()
                 if len(s := line.split()) == 3 and s[1] == "T"}
    data = bytearray(image.read_bytes())
    def branch(site, target):
        delta = target - site - 8
        if delta % 4 or not -(1 << 25) <= delta < (1 << 25):
            raise ValueError(site)
        pack_into("<I", data, site - 0x10000, 0xea000000 | ((delta >> 2) & 0xffffff))

    for site in (0x4d8cc, 0x9c260, 0x40260, 0x7f290, 0x4cab8, 0x4d150,
                 0x3f1c8, 0x47cf4, 0x9873c, 0x484c4, 0x483f8, 0x40084, 0x40118,
                 0x4019c, 0x94430, 0x40200):
        stub = len(data) + 0x10000
        branch(site, stub)
        data.extend(bytes(12))
        pack_into("<III", data, stub - 0x10000, 0xe59f1000, 0, site)
        branch(stub + 4, addresses["platform_mock"])
    branch(0x9f73c, addresses["send_mock"])
    branch(0x9f81c, addresses["recv_mock"])
    for site in (0x70eb8, 0x46480, 0x3b248, 0x8598c, 0x3f648, 0x4d9d4, 0x4e43c,
                 0xa0a6c, 0x4e438, 0x45c00, 0x4e434):
        # Adjacent branch destinations allow a single instruction per site.
        stub = len(data) + 0x10000
        branch(site, stub)
        data.extend(bytes(12))
        pack_into("<III", data, stub - 0x10000, 0xe59f3000, 0, site)
        branch(stub + 4, addresses["observe"])
    path = folder / "workers.bin"
    path.write_bytes(data)
    return run(elf, path)


if __name__ == "__main__":
    harness, stock, port = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        raw = root / "research.bin"
        subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", port, raw], check=True)
        lines = exercise(harness, stock, root)
        if lines != exercise(harness, raw, root):
            raise SystemExit("worker traces differ")
        print(*lines, sep="\n")

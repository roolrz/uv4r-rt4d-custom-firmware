"""Observe the serial subsystem at its event, device and allocator boundaries."""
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
    edges = {0x9f01c:"init", 0xa15f8:"create", 0xa18cc:"start", 0xaa524:"new",
             0x9f050:"give", 0x9f158:"wait", 0x9e87c:"read", 0x4cbf8:"parse",
             0x9e604:"find", 0xa09fc:"alloc", 0x9e8bc:"write", 0xa0a6c:"free"}
    if "standard_mock" in addresses:
        edges = {0xa09fc:"alloc", 0x9e604:"find", 0x9e918:"register", 0x40678:"debug", 0xa03e8:"log", 0x9e464:"tick",
                 0x4cb44:"close", 0x40364:"standard", 0x403d8:"wrapped"}
    for pc, label in edges.items():
        name = label + "_mock"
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
            raise SystemExit("serial traces differ")
        print(*lines, sep="\n")

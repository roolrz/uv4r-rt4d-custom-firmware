"""QEMU-only integration of the in-place application port and relocated C kernel."""
from pathlib import Path
from struct import pack_into
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.simulate import run
from workers import exercise

BASE = 0x10000
KERNEL = 0x170000
HARNESS = 0x180000


def binary(elf, target):
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", elf, target], check=True)
    return target.read_bytes()


def join(app, kernel, folder):
    body = binary(app, folder / "app.bin")
    module = binary(kernel, folder / "kernel.bin")
    if len(body) != 0x15d7c8 or KERNEL + len(module) >= HARNESS - 4096:
        raise ValueError("QEMU guest memory overlap")
    joined = bytearray(body.ljust(KERNEL - BASE, b"\0") + module)
    joined.extend(bytes(-len(joined) % 4))
    output = subprocess.check_output(["arm-none-eabi-nm", kernel], text=True)
    symbols = {s[2]: int(s[0], 16) for line in output.splitlines()
               if len(s := line.split()) == 3 and s[1] == "T"}
    paths = Path("src/kernel/stock.ld").read_text().splitlines()
    vectors = Path("src/vector.ld").read_text().splitlines()
    for line in paths + vectors:
        name, address = line.rstrip(";").split(" = ")
        source, dest = int(address, 16), symbols[name]
        if not (BASE <= source < BASE + len(body) and KERNEL <= dest < KERNEL + len(module)):
            raise ValueError(name)
        if (dest | source) & 3:
            raise ValueError(f"unexpected instruction state at {name}")
        pack_into("<I", joined, source - BASE, 0xea000000 | ((dest - source - 8) >> 2))
    path = folder / "integrated.bin"
    path.write_bytes(joined)
    print(f"Mapped {len(paths)} kernel and {len(vectors)} DSP entries in QEMU")
    return path


if __name__ == "__main__":
    app, kernel, harness, stock, tests, dsp = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp:
        folder = Path(tmp)
        image = join(app, kernel, folder)
        if exercise(harness, stock, folder) != exercise(harness, image, folder):
            raise SystemExit("integrated worker traces differ")
        trace = run(tests, stock)
        if trace != run(tests, image):
            raise SystemExit("integrated queue traces differ")
        print(*trace[:-1], sep="\n")
        if run(dsp, stock) != run(dsp, image):
            raise SystemExit("integrated DSP traces differ")
        print("Combined startup, consumer loops and real queue round trips OK")

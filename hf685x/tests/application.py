"""Trace outgoing calls in disposable QEMU copies only."""
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.commands import END, TABLE, word
from tools.simulate import run


def exercise(elf, original, folder):
    symbols = subprocess.check_output(["arm-none-eabi-nm", elf], text=True)
    addresses = {s[2]: int(s[0], 16) for line in symbols.splitlines()
                 if len(s := line.split()) == 3 and s[1] == "T"}
    image = bytearray(original.read_bytes())
    path = folder / "instrumented.bin"

    def redirect(pc, name, link=False):
        delta = addresses[name] - pc - 8
        if delta % 4 or not -(1 << 25) <= delta < (1 << 25):
            raise ValueError(name)
        op = (0xeb000000 if link else 0xea000000) | ((delta // 4) & 0xffffff)
        image[pc-0x10000:pc-0x10000+4] = op.to_bytes(4, "little")

    redirect(0x33974, "envelope")
    path.write_bytes(image)
    lines = run(elf, path)
    image = bytearray(original.read_bytes())
    for pc in range(TABLE + 239*4, END, 4):
        if word(image, pc) >> 24 == 0xeb:
            redirect(pc, "intercept", True)
    for pc, name in [(0x7eb60, "queue_post"), (0xa0a6c, "free_packet"), (0xa09fc, "frame_alloc"),
                     (0x9ec90, "give"), (0x9eba4, "wait_frame"), (0x3e55c, "complete")]:
        redirect(pc, name)
    # Silence the optional diagnostics check in the outer dispatcher.
    image[0x30678:0x30680] = bytes.fromhex("0000a0e31eff2fe1")
    path.write_bytes(image)
    return lines + run(elf, path, original)


if __name__ == "__main__":
    harness, stock, port = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        raw = root / "port.bin"
        subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", port, raw], check=True)
        reference = exercise(harness, stock, root)
        if reference != exercise(harness, raw, root):
            raise SystemExit("application traces differ")
        print(*reference, sep="\n")

"""Exercise known FM100B receive routines with synthetic signals, entirely in QEMU."""
import argparse
from hashlib import sha256
from math import cos, pi, sin
from pathlib import Path
from random import Random
import struct
import subprocess
from tempfile import TemporaryDirectory

from .unpack import KNOWN, BASE, parse
from .port import SLOTS
from .simulate import run

SPS = 5
LEVELS = (1, 3, -1, -3)
NOISE = (0, 20, 60, 100)


def rrc(k):
    # alpha=0.5, no sample lands on the singularities at +/-0.5 symbols.
    t = k / SPS
    if t == 0:
        return 0.5 + 2 / pi
    return (sin(pi*t/2) + 2*t*cos(1.5*pi*t)) / (pi*t*(1 - 4*t*t))


def signal(trial):
    rng = Random(6853 + trial)
    symbols = [((0x55f7 if trial % 2 == 0 else 0xff5d) >> shift) & 3 for shift in range(14, -1, -2)]
    symbols.extend(rng.randrange(4) for _ in range(184))
    samples = [0.0] * 1200
    for i, symbol in enumerate(symbols):
        for k in range(-20, 21):
            samples[60 + trial % 5 + i*SPS + k] += LEVELS[symbol] * 80 * rrc(k)
    return symbols, [1600 + round(s + rng.gauss(0, NOISE[trial//16])) for s in samples]


def evaluate(samples, expected):
    # Recover timing and gain only from the eight known sync symbols.
    sync = [LEVELS[s] for s in expected[:8]]
    def fit(offset):
        window = samples[offset:offset+8*SPS:SPS]
        gain = sum(x*y for x, y in zip(sync, window)) / sum(x*x for x in sync)
        error = sum((x*gain-y)**2 for x, y in zip(sync, window))
        return (error / gain**2 if gain > 0 else float("inf"), offset, gain)
    _, offset, gain = min(map(fit, range(0, 150)))
    recovered = [min(range(4), key=lambda i: abs(x - gain*LEVELS[i]))
                 for x in samples[offset:offset+192*SPS:SPS]]
    errors = sum(a != b for a, b in zip(recovered, expected))
    return errors


def emulate(folder, app, samples):
    (folder / "app.bin").write_bytes(app)
    (folder / "input.bin").write_bytes(struct.pack("<76800h", *samples))
    source = Path(__file__).with_name("sync_probe.c").resolve()
    subprocess.run(["arm-none-eabi-gcc", "-mcpu=arm926ej-s", "-marm", "-Os",
                    "-ffreestanding", "-nostdlib", "-Wl,-Ttext=0x180000", source,
                    "-o", "probe.elf", "-lgcc"], cwd=folder, check=True)
    return run(folder / "probe.elf", folder / "app.bin", folder / "input.bin")


def verify_shared_literals(stock, image):
    from .recover import classify, disassemble, literal_words
    with TemporaryDirectory() as tmp:
        code, _ = classify(stock, disassemble(stock, Path(tmp)))
    for _, _, start, stop in SLOTS:
        code.difference_update(range(start, stop, 4))
    for addr in literal_words(stock, code):
        offset = addr - BASE
        if 0 <= offset < len(stock) and stock[offset:offset+4] != image[offset:offset+4]:
            raise ValueError(f"external PC-relative literal changed at {addr:#x}")


def compare_port(elf, harness, baseline, stock, samples):
    with TemporaryDirectory() as temp:
        path = Path(temp) / "research.raw"
        subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", elf, path], check=True)
        image = path.read_bytes()
        identical = 0
        cursor = 0
        for name, _, start, stop in SLOTS:
            a, b = start-BASE, stop-BASE
            if image[cursor:a] != stock[cursor:a]:
                raise ValueError(f"unexpected change before {name}")
            if image[a:b] == stock[a:b]:
                # Byte-identical replacements still require a linked C symbol.
                symbols = subprocess.check_output(["arm-none-eabi-nm","-S",elf],text=True)
                expected = {"L_26c10":"voice_enabled", "L_9dc68":"env_read"}.get(name)
                symbol = f"{start:08x} {stop-start:08x} T {expected}"
                if not expected or symbol not in symbols.splitlines():
                    raise ValueError(f"replacement missing at {name}")
                identical += 1
            cursor = b
        if image[cursor:] != stock[cursor:]:
            raise ValueError("unexpected changes beyond ported code")
        verify_shared_literals(stock, image)
        print(f"{len(SLOTS)} C ranges, {identical} bit-identical, no changes outside them")
        print(*run(harness, path), sep="\n")
        if emulate(Path(temp), image, samples) != baseline:
            raise ValueError("research image diverged from stock sync or filter results")
        print("Stock and C port agree on the full detector matrix and 76,800 filtered samples")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--research", nargs=2, type=Path, metavar=("ELF", "HARNESS"))
    args = parser.parse_args()
    data = args.image.read_bytes()
    if sha256(data).hexdigest() != KNOWN:
        parser.error("QEMU addresses require the exact FM100B 1.2.0.32 image")
    app, _ = parse(data)
    trials = [signal(i) for i in range(64)]
    combined = [s for _, block in trials for s in block]
    with TemporaryDirectory() as temp:
        lines = emulate(Path(temp), app, combined)
    if args.research:
        compare_port(*args.research, lines, app, combined)
    print(*lines[:6], sep="\n")
    for index, mode in enumerate([1, 2, 4, 5]):
        columns = ["0/0"] * 4
        columns[index] = "-15/1"
        if lines[index+1].split() != [str(mode), *columns, "-15/2", "10/1", "0/0"]:
            raise RuntimeError("unexpected detector response")
    if not lines[5].endswith(" 0/0 -15/1 0/0"):
        raise RuntimeError("RAM reference substitution failed")
    if len(lines) != 71:
        raise RuntimeError("missing filter output")
    taps = [(k, rrc(k) / SPS) for k in range(-20, 21)]
    errors = [[0, 0] for _ in NOISE]
    for i, (symbols, samples) in enumerate(trials):
        filtered = list(map(int, lines[6+i].split()[1:]))
        if len(filtered) != 1200:
            raise RuntimeError("missing samples")
        matched = [sum((samples[j-k]-1600) * weight for k, weight in taps
                       if 0 <= j-k < len(samples)) for j in range(len(samples))]
        errors[i//16][0] += evaluate(filtered, symbols)
        errors[i//16][1] += evaluate(matched, symbols)
    if errors[0] != [0, 0]:
        raise RuntimeError("ideal waveform regression")
    for sigma, (stock, reference) in zip(NOISE, errors):
        print(f"sigma={sigma}: stock {stock}/3072, reference RRC {reference}/3072 symbol errors")


if __name__ == "__main__":
    main()

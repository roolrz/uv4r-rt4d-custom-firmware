"""Build host C translation units for the classified FM100B ARM application."""
from collections import Counter
from hashlib import sha256
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.recover import BASE, DATA, END, START, classify, disassemble
from functions import entries, emit_unit
from data import emit_constants

# Source grouping is for navigation. Boundaries can cut across call graphs.
REGIONS = {
    BASE: "startup", START: "exceptions", 0x105e8: "dsp", 0x260f4: "voice", 0x273dc: "dsp", 0x29510: "commands",
    0x33974: "dispatcher", 0x3e55c: "capture", 0x3f2ec: "audio",
    0x40000: "radio", 0x4cab8: "serial", 0x4e434: "frames", 0x5079c: "demod",
    0x60000: "services", 0x7e9c4: "workers", 0x80000: "drivers",
    0x9acdc: "board", 0x9e464: "kernel", 0xa1ef4: "runtime", END: "rodata",
    0xd0000: "tables", DATA: "ram_init",
}
HEADER = '''#include "machine.h"
#define N bit(s->cpsr,31)
#define Z bit(s->cpsr,30)
#define C carry(s)
#define V bit(s->cpsr,28)
'''


def generate(binary, folder):
    app = binary.read_bytes()
    if sha256(app).hexdigest() != "56aec0c49ac8a8c8948eb9f0bc787fafee15a2efd57e26d3135dbe6a5267891f":
        raise ValueError("expected stock FM100B application")
    folder.mkdir(exist_ok=True, parents=True)
    with TemporaryDirectory() as tmp:
        ops = disassemble(app, Path(tmp))
        code, _ = classify(app, ops)
    code.update(range(BASE, BASE+32, 4))
    code.update(range(BASE+64, 0x101d8, 4))
    code.update(range(0x101dc, START, 4))
    names, evidence = entries(app, code, ops)
    index = ["start\tend_exclusive\tunit\tsymbol\tevidence\tinstructions\tdirect_targets"]
    emit_constants(app, code, folder)
    pages = {}
    count = Counter()
    stops = []
    regions = sorted(REGIONS)
    for start, end in zip(regions, regions[1:]):
        if start >= END:
            break
        for first in range(start, end, 0x2000):
            limit = min(first + 0x2000, end)
            unit = f"{REGIONS[start]}_{first:06x}"
            path = folder / (unit + ".c")
            with path.open("w") as out:
                print(HEADER, file=out)
                count[unit] = emit_unit(out, unit, first, limit, app, code, ops, names,
                                        evidence, stops, index)
            pages[first] = (limit, unit)
    with (folder / "dispatch.c").open("w") as out:
        print('#include "machine.h"', file=out)
        for _, name in pages.values():
            print(f"void {name}(Cpu *);", file=out)
        print("void execute_block(Cpu *s) {", file=out)
        for end, name in pages.values():
            print(f"    if (s->pc < 0x{end:x}u) {{ {name}(s); return; }}", file=out)
        print("    fault(s, NO_CODE, s->pc);\n}", file=out)
    assert sum(count.values()) == len(code)
    with (folder / "units.tsv").open("w") as out:
        print("start\tend_exclusive\tfile\tcandidates\tother_bytes", file=out)
        for lo, (hi, unit) in pages.items():
            print(f"{lo:#x}\t{hi:#x}\t{unit}.c\t{count[unit]}\t{hi-lo-count[unit]*4}", file=out)
        print(f"{END:#x}\t{BASE+len(app):#x}\tconstants.c\t0\t{BASE+len(app)-END}", file=out)
    (folder / "functions.tsv").write_text("\n".join(index) + "\n")
    (folder / "stops.tsv").write_text("site\top\targuments\n" + "\n".join(stops) + "\n")
    (folder / "sources.txt").write_text("constants.c\ndispatch.c\n" +
                                        "".join(name+".c\n" for _, name in pages.values()))
    print(f"{len(code)} candidates, {len(pages)} C units, {len(stops)} explicit stops")


if __name__ == "__main__":
    generate(*map(Path, sys.argv[1:]))

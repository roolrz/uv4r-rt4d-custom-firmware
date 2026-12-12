"""Local navigation index. Keep speculative ARM reachability out of C coverage."""
from collections import defaultdict
from pathlib import Path
from struct import unpack_from
from tempfile import TemporaryDirectory
import sys

from .commands import routes
from .recover import BASE, END, DATA, BRANCH, NAMES, classify, disassemble

TASKS = {
    0x4d0d0: "uart_task", 0x3e904: "frame_rx_task",
    0x3f2ec: "codec_ad", 0x3f7e4: "codec_da",
    0x7e9c4: "sp", 0x7ea34: "ccl", 0x7eadc: "key", 0x7eaa4: "atc",
    0x7e9fc: "msgproc", 0x7ea6c: "app", 0x9e580: "main",
    0x9e9ec: "idle", 0xa1e2c: "timer",
}


def index(binary, folder):
    app = binary.read_bytes()
    with TemporaryDirectory() as temp:
        ops = disassemble(app, Path(temp))
        code, _ = classify(app, ops)
    names = {**NAMES, **TASKS}
    for line in (Path("src/kernel/stock.ld").read_text() + Path("src/vector.ld").read_text()).splitlines():
        name, pc = line.rstrip(";").split(" = ")
        names[int(pc, 16)] = name
    command_ids = defaultdict(list)
    for cmd, _, _, dest, _ in routes(app):
        if dest:
            command_ids[dest].append(f"{cmd:02x}")
    callers = defaultdict(list)
    with (folder / "calls.tsv").open("w") as calls, (folder / "literals.tsv").open("w") as refs:
        print("site\ttarget\tname", file=calls)
        print("site\tpool\tvalue\tpossible_region\tinitial_image_address", file=refs)
        for pc in sorted(code):
            match = BRANCH.match(ops[pc])
            if match and match[1] == "bl":
                dest = int(match[2], 16)
                callers[dest].append(pc)
                print(f"{pc:#x}\t{dest:#x}\t{names.get(dest, '')}", file=calls)
            inst = unpack_from("<I", app, pc - BASE)[0]
            # LDR Rd,[pc,+/-imm12] in ARM state.
            if inst & 0x0f7f0000 != 0x051f0000:
                continue
            pool = pc + 8 + (inst & 4095) * (1 if inst & (1 << 23) else -1)
            if pool % 4 or not BASE <= pool <= BASE + len(app) - 4:
                continue
            value = unpack_from("<I", app, pool - BASE)[0]
            initial = ""
            if BASE <= value < END:
                region = "code-or-constant"
            elif END <= value < DATA:
                region = "rodata"
            elif 0x400020 <= value < 0x411bf0:
                region = "data"
                initial = hex(DATA + value - 0x400020)
            elif 0x411bf0 <= value < 0x438838:
                region = "bss"
            else:
                region = "unknown"
            print(f"{pc:#x}\t{pool:#x}\t{value:#x}\t{region}\t{initial}", file=refs)
    with (folder / "entries.tsv").open("w") as entries:
        print("candidate\tname\tdirect_calls\tuart_commands\tevidence", file=entries)
        for pc in sorted(callers.keys() | command_ids.keys() | TASKS.keys()):
            evidence = []
            if pc in callers:
                evidence.append("BL")
            if pc in TASKS:
                evidence.append("task")
            if pc in command_ids:
                evidence.append("command")
            print(hex(pc), names.get(pc, ""), len(callers[pc]), ",".join(command_ids[pc]),
                  "+".join(evidence), sep="\t", file=entries)


if __name__ == "__main__":
    index(*map(Path, sys.argv[1:]))

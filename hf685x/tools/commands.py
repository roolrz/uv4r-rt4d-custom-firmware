"""Recover the standard UART switch from a private FM100B application."""
from pathlib import Path
from struct import unpack_from
import sys

TABLE = 0x33ae8
DEFAULT = 0x339bc
END = 0x3446c


def word(app, pc):
    return unpack_from("<I", app, pc - 0x10000)[0]


def target(app, pc):
    offset = word(app, pc) & 0xffffff
    return pc + 8 + 4 * ((offset ^ 0x800000) - 0x800000)


def routes(app):
    for cmd in range(1, 240):
        entry = word(app, TABLE + 4*(cmd-1))
        if entry == DEFAULT:
            yield cmd, entry, "IGNORE", 0, 0
            continue
        if not TABLE + 239*4 <= entry < END or entry % 4:
            raise ValueError(hex(entry))
        pc = entry
        arg = 0
        if cmd in (1, 0x12, 0x2b):
            pc += 16
            kind = "PACKET"
        elif cmd in (0x2e, 0x30):
            pc += 20
            kind = "PACKET"
        elif cmd == 0x3e:
            pc += 24
            kind = "NOTIFY"
        elif word(app, pc) == 0xe1a00004:
            pc += 4
            kind = "PACKET"
        elif word(app, pc) >> 24 == 0xeb:
            kind = "NO_ARGS"
        elif word(app, pc) >> 12 in (0xe59f0, 0xe59f1):
            second = (word(app, pc) >> 12) & 1
            kind = "PACKET_CONST" if second else "CONSTANT"
            arg = word(app, pc + 8 + (word(app, pc) & 4095))
            pc += 8 if second else 4
        else:
            raise ValueError(f"unknown command arm at {pc:x}")
        if word(app, pc) >> 24 != 0xeb:
            raise ValueError(f"expected call at {pc:x}")
        yield cmd, entry, kind, target(app, pc), arg


if __name__ == "__main__":
    app = Path(sys.argv[1]).read_bytes()
    folder = Path(sys.argv[2])
    rows = list(routes(app))
    with (folder / "commands.tsv").open("w") as out:
        print("command\tbranch\tform\tcallee\tconstant", file=out)
        for cmd, pc, kind, fn, arg in rows:
            print(f"{cmd:#04x}\t{pc:#x}\t{kind}\t{fn:#x}\t{arg:#x}", file=out)
    with (folder / "commands.inc").open("w") as out:
        for cmd, _, kind, fn, arg in rows:
            if kind != "IGNORE":
                print(f"    [{cmd:#04x}] = {{ {kind}, {fn:#x}, {arg:#x} }},", file=out)

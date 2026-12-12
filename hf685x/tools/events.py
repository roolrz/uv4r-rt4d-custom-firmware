"""Recover the 16-bit event decision tree in the pinned offline image."""
from pathlib import Path
import sys
from .commands import word, target
from hashlib import sha256

# Entry points with state changes, multiple calls or argument-dependent logic.
SPECIAL = {
    0x354f4:"ANALOG_START", 0x35508:"ANALOG_PACKET", 0x34574:"CHANNEL_MODE",
    0x3552c:"CALL_VARIANT", 0x35290:"CLEAR_STARTED", 0x355ec:"DELAYED_STATUS",
    0x35618:"ENABLE_COMMANDS", 0x35634:"CHECK_WAKE", 0x352a8:"START_CONFIRM",
    0x34d2c:"WAKE", 0x355c4:"CALL_REMINDER",
}


def literal_at(app, pc):
    ins = word(app, pc)
    offset = ins & 4095
    return word(app, pc+8+(offset if ins & (1<<23) else -offset))


def entry(app, event):
    pc = 0x34498
    literal = difference = None
    for _ in range(100):
        if pc == 0x34504:
            return None
        ins = word(app, pc)
        if ins >> 12 in (0xe59f3, 0xe51f3):
            value = literal_at(app, pc)
            if value > 65535:
                return pc
            literal = value
        elif ins >> 8 == 0xe28330:
            literal += ins & 255
        elif ins >> 8 == 0xe24330:
            literal -= ins & 255
        elif ins == 0xe1550003:
            difference = event - literal
        elif ins >> 12 == 0xe3550:
            rotation = (ins >> 8 & 15)*2
            value = ins & 255
            difference = event - ((value >> rotation | value << (32-rotation)) & 0xffffffff)
        elif ins >> 24 in (0x0a, 0x1a, 0x3a, 0x8a):
            take = {0:difference == 0, 1:difference != 0,
                    3:difference < 0, 8:difference > 0}
            if take[ins >> 28]:
                pc = target(app, pc)
                continue
        else:
            return pc
        pc += 4
    raise ValueError(f"unbounded decision tree at {pc:x}")


def action(app, event, pc):
    if pc in SPECIAL:
        return SPECIAL[pc], 0, 0
    ins = word(app, pc)
    if ins == 0xe1a00004:
        kind, arg, call = "DELIVER", 0, pc+4
    elif ins >> 24 == 0xeb:
        kind, arg, call = "SIGNAL", 0, pc
    elif ins >> 8 == 0xe3a010 and word(app, pc+4) == 0xe1a00004:
        kind, arg, call = "FORWARD", ins & 255, pc+8
    elif ins == 0xe1a01004:
        if pc in (0x3566c, 0x34b8c):
            match = literal_at(app, pc-4)
            arg = word(app, pc+(8 if event == match else 12)) & 255
            call = pc+16
        else:
            arg, call = word(app, pc+4) & 255, pc+8
        kind = "CONFIRM" if target(app, call) == 0x3270c else "CHANNEL_CONFIRM"
    else:
        raise ValueError(f"unknown event arm {pc:x}")
    if word(app, call) >> 24 != 0xeb or target(app, call+4) != 0x34504:
        raise ValueError(f"bad call at {call:x}")
    return kind, target(app, call), arg


def generate(root):
    app = (root/"app.bin").read_bytes()
    if sha256(app).hexdigest() != "56aec0c49ac8a8c8948eb9f0bc787fafee15a2efd57e26d3135dbe6a5267891f":
        raise ValueError("unknown FM100B application")
    rows = []
    for event in range(1, 65536):
        pc = entry(app, event)
        if pc:
            rows.append((event, pc, *action(app, event, pc)))
    if len(rows) != 159:
        raise ValueError("unexpected event count")
    with (root/"events.tsv").open("w") as table, (root/"events.inc").open("w") as inc:
        print("event\tbranch\taction\tcallee\targument", file=table)
        for event, pc, kind, fn, arg in rows:
            print(f"{event:#x}\t{pc:#x}\t{kind}\t{fn:#x}\t{arg:#x}", file=table)
            print(f"    {{ {event:#x}, {kind}, {fn:#x}, {arg:#x} }},", file=inc)


if __name__ == "__main__":
    generate(Path(sys.argv[1]))

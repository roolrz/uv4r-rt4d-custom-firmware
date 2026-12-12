"""One-time local import of the known ARM application into editable GAS sources."""
from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
import re
from struct import unpack_from
import subprocess
from tempfile import TemporaryDirectory

from .unpack import BASE, KNOWN, parse

START = 0x10220
END = 0xb8d9c
DATA = 0x15bbf8
NAMES = {
    0x10000: "vectors", 0x10040: "reset", 0x101dc: "copy_data", 0x101fc: "clear_bss",
    0x10360: "trap_undef", 0x10380: "trap_prefetch", 0x103a0: "trap_data",
    0x103c0: "trap_reserved", 0x103e0: "trap_swi", 0x10400: "trap_irq",
    0x10420: "trap_fiq", 0x105e8: "fir17", 0x1072c: "fir65",
    0x33750: "uart_checksum", 0x33974: "dispatch_message", 0x33ae8: "uart_commands",
    0x3e904: "frame_rx_task", 0x3ebb0: "frame_rx_init", 0x3f648: "uart_receive",
    0x5079c: "rx_filter", 0x52ac8: "detect_sync", 0x98e04: "partition_entry",
    0x9e5c8: "system_entry", 0x159de0: "partition_table", 0xd287c: "fir65_weights",
}
PARTS = {START: "exceptions", 0x105e8: "dsp", 0x30000: "commands", 0x40000: "radio",
         0x50000: "demod", 0x60000: "services", 0x80000: "drivers", 0x9e5c8: "runtime",
         END: "constants", 0xd0000: "tables", DATA: "ram_init"}
BRANCH = re.compile(r"^(b(?:l)?(?:eq|ne|cs|cc|hs|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|al)?)\s+0x([\da-f]+)$")


def disassemble(app, folder):
    path = folder / "code"
    path.write_bytes(app[:END-BASE])
    lines = subprocess.check_output(["arm-none-eabi-objdump", "-D", "-z", "-marm", "-bbinary",
                                     "--adjust-vma=0x10000", path], text=True)
    ops = {}
    for line in lines.splitlines():
        match = re.match(r"\s*([0-9a-f]+):\s+[0-9a-f]{8}\s+(.*)", line)
        if match:
            ops[int(match[1], 16)] = match[2].split("@")[0].strip()
    return ops


# Additional leaf helpers and shared tails, checked in the fixed input.
# Many of these have no PUSH, no BL callers, or a register-indirect caller.
LEAVES = {
    0x109c0, 0x109e8, 0x10d00, 0x10d10, 0x10d60, 0x10e40, 0x10e4c,
    0x11228, 0x11238, 0x11244, 0x112a0, 0x112c4, 0x15ac4, 0x15c68,
    0x15c88, 0x15cdc, 0x16020, 0x1685c, 0x1699c, 0x169c4, 0x169f8,
    0x16a20, 0x16c3c, 0x16c6c, 0x16c88, 0x16d4c, 0x17270, 0x17cf4,
    0x19c70, 0x1d62c, 0x255b4, 0x26b10, 0x26c10, 0x2801c, 0x283c4,
    0x283d8, 0x2885c, 0x288d4, 0x28b4c, 0x28d3c, 0x290f0,
    0x16054, 0x16068, 0x16078, 0x160bc, 0x160dc, 0x288dc, 0x28d4c, 0x290f8,
}


def classify(app, ops):
    def word(pc):
        return unpack_from("<I", app, pc-BASE)[0]

    # Roots include vector handlers, direct calls, function prologues, and
    # pointers in jump tables. These are candidates, not a proof of execution.
    roots = {p for p in NAMES if START <= p < END and p != 0x33ae8}
    roots.update(LEAVES)
    for pc, op in ops.items():
        if op.startswith("push") and "lr" in op:
            roots.add(pc)
        target = word(pc)
        if START <= target < END and not target % 4:
            roots.add(target)
        branch = BRANCH.match(op)
        if branch and branch[1] == "bl":
            roots.add(int(branch[2], 16))
    # Some leaf functions are referenced solely by pointers in read-only
    # tables or RAM initializers. Reject random data that only looks aligned.
    for offset in range(END, BASE + len(app), 4):
        ptr = word(offset)
        if START <= ptr < END and ptr % 4 == 0 and word(ptr) >> 28 == 14:
            roots.add(ptr)
    todo = list(roots)
    code = set()
    labels = set(NAMES)
    while todo:
        pc = todo.pop()
        while START <= pc < END and pc not in code and not 0x10574 <= pc < 0x105c4:
            op = ops.get(pc, "")
            if not op or op.startswith(".") or word(pc) == 0:
                break
            branch = BRANCH.match(op)
            if branch:
                dest = int(branch[2], 16)
                if dest not in ops or (dest < START and dest not in NAMES):
                    break
                labels.add(dest)
                todo.append(dest)
            code.add(pc)
            # ARMv4-style indirect call sequence also used on this ARM926.
            if op.startswith("bx\t") and re.match(r"mov\s+lr, pc$", ops.get(pc-4, "")):
                todo.append(pc+4)
            # Inline jump tables may contain branches instead of pointers.
            if re.match(r"addls\s+pc, pc, .*, lsl #2", op):
                entry = pc + 8
                while ops.get(entry, "").startswith("b\t"):
                    todo.append(entry)
                    entry += 4
            if re.match(r"^(b\s|bx\s|pop\s+.*pc|ldm(?:ia|ib|da|db|fd)?\s+sp!.*pc|(?:mov|ldr|add|sub)\s+pc,)", op):
                break
            pc += 4
    # A load from a literal pool outranks a speculative code pointer.
    code.difference_update(literal_words(app, code))
    return code, labels | (roots & code)


def literal_words(app, code):
    pools = set()
    for pc in code:
        value = unpack_from("<I", app, pc - BASE)[0]
        if value & 0x0f7f0000 == 0x051f0000:
            offset = value & 4095
            pools.add(pc + 8 + (offset if value & 0x800000 else -offset))
    return pools


def render(app, ops, code, labels, raw):
    def name(addr):
        return NAMES.get(addr, f"L_{addr:05x}")

    parts = {}
    owners = {}
    for pc in range(START, BASE + len(app), 4):
        if pc in PARTS:
            part = PARTS[pc] + ".S"
            out = parts[part] = []
        if pc == 0x10574:
            out.append('.include "src/layout.S"')
        if 0x10574 <= pc < 0x105c4:
            continue
        if pc == END:
            out.append('.section .rodata,"a",%progbits')
        if pc == DATA:
            out.append('.section .data,"aw",%progbits')
        if pc in labels:
            out.append(name(pc) + ":")
        value = unpack_from("<I", app, pc-BASE)[0]
        if pc not in code:
            # The UART jump table is known to hold absolute ARM pointers.
            if 0x33ae8 <= pc < 0x33ae8 + 239*4 and value in labels:
                out.append(f"    .word {name(value)}")
            elif pc >= END and out and out[-1].startswith("    .word 0x") and out[-1].count(",") < 7:
                out[-1] += f", 0x{value:08x}"
            else:
                out.append(f"    .word 0x{value:08x}")
            continue
        op = ops[pc]
        if op.startswith(("mcr", "mrc")):
            op = re.sub(r"\bcr(\d+)", r"c\1", op.replace("15,", "p15,", 1))
            op = re.sub(r"\{([0-7])\}", r"\1", op)
        branch = BRANCH.match(op)
        if branch:
            op = f"{branch[1]} {name(int(branch[2], 16))}"
        if pc in raw:
            op = f".inst 0x{value:08x}  @ {op}"
        out.append("    " + op)
        owners[part, len(out)] = pc
    return parts, owners


def recover(app, prefix, dest, temp):
    ops = disassemble(app, temp)
    code, labels = classify(app, ops)
    raw = set()
    for _ in range(5):
        parts, owners = render(app, ops, code, labels, raw)
        includes = ['.include "src/reset.S"']
        for part, lines in parts.items():
            (temp / part).write_text("\n".join(lines)+"\n")
            includes.append(f'.include "{part}"')
        (temp / "image.S").write_text("\n".join(includes)+"\n")
        obj, elf, binary = [temp / f"test.{suffix}" for suffix in ("o", "elf", "bin")]
        result = subprocess.run(["arm-none-eabi-as", "-mcpu=arm926ej-s", "-I", temp,
                                 temp / "image.S", "-o", obj], capture_output=True, text=True)
        if result.returncode:
            rejected = {owners.get((file, int(line))) for file, line in
                        re.findall(r"(\w+\.S):(\d+): Error:", result.stderr)}
            if None in rejected or not rejected - raw:
                raise RuntimeError(result.stderr[:1200])
            raw.update(rejected)
            continue
        subprocess.run(["arm-none-eabi-ld", "-T", "src/fm100.ld", obj, "-o", elf], check=True)
        subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", elf, binary], check=True)
        built = binary.read_bytes()
        if built == app:
            tree = temp / "local"
            tree.mkdir()
            for part in [*parts, "image.S"]:
                (temp / part).replace(tree / part)
            (tree / "prefix.hex").write_text(prefix.hex()+"\n")
            tree.rename(dest)
            print(f"{len(code)-len(raw)} generated ARM mnemonics, {len(raw)} exact encodings")
            return
        if len(built) != len(app):
            raise RuntimeError("image length mismatch")
        for i in range(0, len(app), 4):
            if built[i:i+4] != app[i:i+4]:
                pc = i+BASE
                if pc not in code or pc in raw:
                    raise RuntimeError(f"unexpected mismatch at {pc:#x}")
                raw.add(pc)
    raise RuntimeError("assembly did not converge")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("dest", type=Path)
    args = parser.parse_args()
    data = args.image.read_bytes()
    if sha256(data).hexdigest() != KNOWN:
        parser.error("this importer requires the exact FM100B 1.2.0.32 file")
    application, header = parse(data)
    if args.dest.exists():
        parser.error("import destination already exists, choose a fresh BUILD directory")
    args.dest.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=args.dest.parent) as scratch:
        recover(application, header[:76], args.dest, Path(scratch))

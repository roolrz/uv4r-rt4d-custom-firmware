"""Lower one ARM-state instruction to explicit C operations at import time."""
COND = ("Z", "!Z", "C", "!C", "N", "!N", "V", "!V", "C && !Z", "!C || Z",
        "N == V", "N != V", "!Z && (N == V)", "Z || (N != V)", "", "INVALID")
SHIFTS = ("LSL", "LSR", "ASR", "ROR")


def imm(value):
    return f"0x{value & 0xffffffff:x}u"


def reg(index):
    return f"s->r[{index}]" if index < 15 else "s->pc"


def operand(w, read, flags=False):
    if w & (1 << 25):
        rot = ((w >> 8) & 15) * 2
        x = w & 255
        v = ((x >> rot) | (x << (32 - rot))) & 0xffffffff
        if rot and flags:
            return f"(set_c(s, {v >> 31}), {imm(v)})"
        return imm(v)
    rm = read(w & 15)
    kind = SHIFTS[(w >> 5) & 3]
    if w & 16:
        amount = f"({read((w >> 8) & 15)} & 255)"
    else:
        amount = (w >> 7) & 31
        if not amount:
            if kind == "LSL":
                return rm
            if kind == "ROR":
                kind = "RRX"
            amount = 32
    return f"shift(s, {rm}, {kind}, {amount}, {int(flags)})"


def alu(w, read):
    op = (w >> 21) & 15
    rd = (w >> 12) & 15
    update = bool(w & (1 << 20))
    arithmetic = op in (2, 3, 4, 5, 6, 7, 10, 11)
    a = read((w >> 16) & 15)
    b = operand(w, read, update and not arithmetic and rd != 15)
    if arithmetic:
        if op in (3, 7):
            a, b = b, a
        minus = op in (2, 3, 6, 7, 10)
        if minus:
            b = f"~({b})"
        c = "carry(s)" if op in (5, 6, 7) else str(int(minus))
        if update and rd != 15:
            expr = f"add_flags(s, {a}, {b}, {c})"
        else:
            expr = f"{a} + {b} + {c}"
    else:
        expr = {0: f"{a} & {b}", 1: f"{a} ^ {b}", 8: f"{a} & {b}",
                9: f"{a} ^ {b}", 12: f"{a} | {b}", 13: b,
                14: f"{a} & ~({b})", 15: f"~({b})"}[op]
        if update and rd != 15:
            expr = f"nz(s, {expr})"
    if op in (8, 9, 10, 11):
        if not update:
            raise ValueError("miscellaneous opcode")
        return f"(void){expr};"
    tail = " set_status(s, s->spsr);" if rd == 15 and update else ""
    return f"{reg(rd)} = {expr};{tail}"


def transfer(w, read, extra):
    rn, rd = (w >> 16) & 15, (w >> 12) & 15
    load = bool(w & (1 << 20))
    pre = bool(w & (1 << 24))
    if extra:
        offset = imm(((w >> 4) & 240) | (w & 15)) if w & (1 << 22) else read(w & 15)
        form = (w >> 5) & 3
        pair = not load and form >= 2
        signed = load and form >= 2
        width = 4 if pair else 1 if form == 2 else 2
        if pair:
            load = form == 2
    else:
        offset = operand(w & ~(1 << 25), read) if w & (1 << 25) else imm(w & 4095)
        width = 1 if w & (1 << 22) else 4
        pair = signed = False
    sign = "+" if w & (1 << 23) else "-"
    base = read(rn)
    lines = [f"U next = {base} {sign} {offset};", f"U addr = {'next' if pre else base};"]
    for i in range(2 if pair else 1):
        address = "addr + 4" if i else "addr"
        if load:
            cast = f"(int{width*8}_t)" if signed else ""
            expr = f"{cast}read_mem(s, {address}, {width})"
            if rd + i == 15:
                lines.append(f"exchange(s, {expr});")
            else:
                lines.append(f"{reg(rd+i)} = {expr};")
        else:
            lines.append(f"write_mem(s, {address}, {read(rd+i)}, {width});")
    if not pre or w & (1 << 21):
        lines.append(f"{reg(rn)} = next;")
    return " ".join(lines)


def multiple(w, read):
    base = reg((w >> 16) & 15)
    regs = [i for i in range(16) if w & (1 << i)]
    up, pre = bool(w & (1 << 23)), bool(w & (1 << 24))
    size = 4 * len(regs)
    offset = (0 if up else -size) + (4 if up == pre else 0)
    lines = [f"U base = {base};"]
    for i, r in enumerate(regs):
        addr = f"base + ({offset + i*4})"
        if w & (1 << 20):
            v = f"read_mem(s, {addr}, 4)"
            lines.append(f"exchange(s, {v});" if r == 15 else f"{reg(r)} = {v};")
        else:
            lines.append(f"write_mem(s, {addr}, {read(r)}, 4);")
    if w & (1 << 21):
        lines.append(f"{base} = base {'+' if up else '-'} {size};")
    if w & (1 << 22):
        if 15 not in regs:
            raise ValueError("user-bank transfer")
        lines.append("set_status(s, s->spsr);")
    return " ".join(lines)


def lower(pc, w, op):
    def read(i):
        return imm(pc + 8) if i == 15 else reg(i)
    rn, rd, rs, rm = [(w >> shift) & 15 for shift in (16, 12, 8, 0)]
    a, b = read(rm), read(rs)
    mnemonic = op.split()[0]
    group = (w >> 25) & 7
    if mnemonic == "udf":
        return f"fault(s, UNDEFINED, {imm(pc)});"
    if mnemonic in ("mcr", "mrc"):
        if (w >> 8) & 15 != 15 or w & 15 or (w >> 21) & 7:
            raise ValueError(op)
        sub = (w >> 5) & 7
        if rn == 7 and sub == 4 and mnemonic == "mcr":
            return f"fault(s, WAIT_INTERRUPT, {imm(pc)});"
        if sub or rn not in (1, 9):
            raise ValueError(op)
        target = "s->control" if rn == 1 else "s->c9"
        action = f"{reg(rd)} = {target};" if mnemonic == "mrc" else f"{target} = {read(rd)};"
        return f"if (!s->model_cp15) {{ fault(s, PLATFORM, {imm(pc)}); }} else {{ {action} }}"
    if mnemonic == "mrs":
        return f"{reg(rd)} = s->{'spsr' if w & (1<<22) else 'cpsr'};"
    if mnemonic == "msr":
        mask = sum(255 << (i*8) for i in range(4) if w & (1 << (16+i)))
        status = "spsr" if w & (1 << 22) else "cpsr"
        expr = f"(s->{status} & ~{imm(mask)}) | ({operand(w, read)} & {imm(mask)})"
        return f"s->spsr = {expr};" if status == "spsr" else f"set_status(s, {expr});"
    if group == 5:
        delta = ((w & 0xffffff) ^ 0x800000) - 0x800000
        link = f"s->r[14] = {imm(pc+4)}; " if w & (1 << 24) else ""
        return link + f"s->pc = {imm(pc + 8 + 4*delta)};"
    if group == 4:
        return multiple(w, read)
    if mnemonic.startswith(("bx", "blx")):
        link = f" s->r[14] = {imm(pc+4)};" if w & 32 else ""
        return f"exchange(s, {a});{link}"
    if mnemonic.startswith("clz"):
        return f"{reg(rd)} = {a} ? (U)__builtin_clz({a}) : 32u;"
    if mnemonic.startswith("q"):
        x = f"(int32_t){read(rn)}"
        if mnemonic.startswith("qd"):
            x = f"(int32_t)saturate(s, 2LL * {x})"
        sign = "-" if "sub" in mnemonic else "+"
        return f"{reg(rd)} = saturate(s, (int64_t)(int32_t){a} {sign} {x});"
    if mnemonic.startswith(("smul", "smla", "umull", "umlal", "mul", "mla")):
        # DSP multiplies encode half selection in bits 5..6. A condition
        # suffix (e.g. smultbne at 0x15fbc) follows the two half selectors.
        half = (w & 0x0f900090) in (0x01000080, 0x01800080)
        if half:
            a = f"(int16_t)({a} >> {16 if w & 32 else 0})"
            b = f"(int16_t)({b} >> {16 if w & 64 else 0})"
        elif mnemonic[0] == "s":
            a, b = f"(int32_t){a}", f"(int32_t){b}"
        product = f"(int64_t){a} * {b}" if mnemonic[0] == "s" else f"(Wide){a} * {b}"
        if mnemonic.startswith(("smlal", "smull", "umlal", "umull")):
            expr = f"(Wide)({product})"
            if "mlal" in mnemonic:
                expr += f" + (((Wide){read(rn)} << 32) | {read(rd)})"
            return f"Wide value = {expr}; {reg(rd)} = (U)value; {reg(rn)} = value >> 32;"
        if mnemonic.startswith("smla"):
            product = f"accumulate(s, {product} + (int32_t){read(rd)})"
        elif mnemonic.startswith("mla"):
            product += f" + {read(rd)}"
        if w & (1 << 20):
            product = f"nz(s, {product})"
        return f"{reg(rn)} = {product};"
    if group in (2, 3):
        return transfer(w, read, False)
    if group == 0 and w & 0x90 == 0x90 and w & 0x60:
        return transfer(w, read, True)
    if group <= 1:
        return alu(w, read)
    raise ValueError(op)


def local_branch(pc, w, sites):
    # Direct B only. BL calls and indirect returns exit the current group.
    if w & 0x0f000000 == 0x0a000000:
        delta = ((w & 0xffffff) ^ 0x800000) - 0x800000
        target = pc + 8 + delta * 4
        if target in sites:
            return target
    return None


def translate(pc, w, op, jump, follows):
    body = lower(pc, w, op)
    cond = COND[w >> 28]
    if cond == "INVALID":
        raise ValueError(op)
    if jump is not None:
        body = f"goto loc_{jump:x};"
    elif "s->pc =" in body or "exchange(s," in body:
        body += " return;"
    if cond:
        body = f"if ({cond}) {{ {body} }}"
    if not follows:
        body += " return;"
    return f"case {imm(pc)}: if (!begin_step(s, {imm(pc)})) return; {{ {body} }}"

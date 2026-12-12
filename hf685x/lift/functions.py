"""Split translated code at candidate entries while keeping per-PC stepping."""
from collections import defaultdict
from pathlib import Path
import re
from struct import unpack_from

from arm import local_branch, translate
from tools.recover import BASE, NAMES, BRANCH, LEAVES
from tools.references import TASKS


def entries(app, code, ops):
    evidence = defaultdict(set)
    names = {**TASKS, **NAMES}
    for path in ("src/kernel/stock.ld", "src/vector.ld"):
        for row in Path(path).read_text().splitlines():
            name, pc = row.rstrip(";").split(" = ")
            names[int(pc,16)] = name
    for row in Path("src/port.ld").read_text().splitlines():
        alias = re.fullmatch(r"L_([0-9a-f]+) = (\w+);", row)
        external = re.fullmatch(r"(\w+) = 0x([0-9a-f]+);", row)
        if alias:
            names[int(alias[1],16)] = alias[2]
        if external:
            names.setdefault(int(external[2],16),external[1])
    # These worker services are tail-call destinations. The MOV at
    # 0x48694 precedes the push and must stay with the following body.
    for pc in {0x47b20, 0x48694, 0x83574} & code:
        evidence[pc].add("worker-service")
    for pc in names.keys() & code:
        evidence[pc].add("named")
    for pc in LEAVES & code:
        evidence[pc].add("leaf")
    for pc in code:
        w = unpack_from("<I",app,pc-BASE)[0]
        branch = BRANCH.match(ops[pc])
        if branch and (w & 0x0f000000) == 0x0b000000:
            target = int(branch[2],16)
            if target in code:
                evidence[target].add("call")
        if ops[pc].startswith("push") and "lr" in ops[pc]:
            evidence[pc].add("prologue")
    # PUSH often appears after an initial comparison at a direct call
    # target. Keep that prefix with its body when no second entry is known.
    for pc in list(evidence):
        if (evidence[pc] == {"prologue"} and pc-4 in evidence and
                not BRANCH.match(ops[pc-4]) and not ops[pc-4].startswith(("bx","pop"))):
            del evidence[pc]
    return names,evidence


def label_hint(app,sites):
    # Diagnostic names are clues, not established function signatures.
    hints=set()
    for pc in sites:
        word=unpack_from("<I",app,pc-BASE)[0]
        if word & 0x0f7f0000 != 0x051f0000:
            continue
        delta=word & 4095
        pool=pc+8+(delta if word & 0x800000 else -delta)
        if not BASE<=pool<=BASE+len(app)-4:
            continue
        address=unpack_from("<I",app,pool-BASE)[0]
        if not BASE<=address<BASE+len(app):
            continue
        raw=app[address-BASE:address-BASE+81]
        match=re.match(rb"([a-zA-Z][a-zA-Z0-9_]{5,78})\x00",raw)
        if match and (b"_" in match[1] or re.search(rb"[a-z][A-Z]",match[1])):
            hints.add(match[1].decode("ascii"))
    if len(hints)==1:
        return "ref_"+hints.pop()
    return "sub"


def emit_unit(out, unit, first, limit, app, code, ops, names, evidence, stops, index):
    groups = {}
    group = None
    for pc in range(first,limit,4):
        if pc not in code:
            continue
        if group is None or pc in evidence:
            group = pc
            groups[group] = []
        groups[group].append(pc)
    handlers = []
    for start, sites in groups.items():
        label = names.get(start)
        if not label:
            label = label_hint(app,sites) if start in evidence else "continued"
        symbol = f"guest_{label}_{start:x}"
        targets = set()
        handlers.append((sites[-1]+4,symbol))
        print(f"static void {symbol}(Cpu *s) {{\n    switch (s->pc) {{",file=out)
        within = set(sites)
        jumps = {pc: local_branch(pc, unpack_from("<I",app,pc-BASE)[0],within)
                 for pc in sites}
        labels = set(jumps.values())
        for pc in sites:
            if pc in labels:
                print(f"    loc_{pc:x}:",file=out)
            word = unpack_from("<I", app, pc-BASE)[0]
            stmt = translate(pc, word, ops[pc], jumps[pc], pc+4 in within)
            if "fault(" in stmt:
                stops.append(f"{pc:#x}\t{ops[pc]}")
            branch = BRANCH.match(ops[pc])
            if branch:
                target = int(branch[2],16)
                if word & 0x01000000:
                    targets.add(target)
                if target in names:
                    print(f"    /* {branch[1]} {names[target]} */",file=out)
            elif word & 0x0f7f0000 == 0x051f0000:
                delta = word & 4095
                addr = pc + 8 + (delta if word & 0x800000 else -delta)
                if BASE <= addr <= BASE+len(app)-4:
                    value = unpack_from("<I",app,addr-BASE)[0]
                    print(f"    /* literal {addr:#x} = {value:#x} */",file=out)
            print("    " + stmt,file=out)
        print("    default: fault(s, NO_CODE, s->pc);\n    }\n}\n",file=out)
        reason = "+".join(sorted(evidence.get(start,{"continuation"})))
        index.append(f"{start:#x}\t{sites[-1]+4:#x}\t{unit}.c\t{symbol}\t{reason}\t{len(sites)}\t"
                     + ",".join(map(hex,sorted(targets))))
    print(f"void {unit}(Cpu *s) {{",file=out)
    for end,symbol in handlers:
        print(f"    if (s->pc < {end:#x}u) {{ {symbol}(s); return; }}",file=out)
    print("    fault(s, NO_CODE, s->pc);\n}",file=out)
    return sum(map(len,groups.values()))

"""Partition SP and CCL comparison trees by their 16-bit message selector."""
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from .events import literal_at
from .recover import disassemble

ROOTS=(0x3aa4c,0x3accc,0x3adf8,0x3af00,0x3b008,0x6ef6c,0x6f494)


def walk(app, ops, start):
    """Split intervals at comparisons. Stop when execution needs RAM or calls."""
    def visit(pc, lo, hi, registers, difference=None):
        def operand(value):
            if value.startswith("#"):
                return int(value[1:])
            return registers[value]
        for _ in range(100):
            if not (0x3aa4c<=pc<0x3b190 or 0x6ef6c<=pc<0x70d88):
                return [(lo,hi,pc,registers["r0"],False)]
            op, *args = ops[pc].replace(","," ").split()
            if op=="push" or (op=="pop" and "lr}" in args):
                pass
            elif op=="mov" or (op=="moveq" and difference==0):
                registers[args[0]]=operand(args[1])
            elif op=="moveq":
                pass
            elif op=="ldr" and args[1].startswith("[pc"):
                registers[args[0]]=literal_at(app,pc)
            elif op in ("add","sub"):
                sign=1 if op=="add" else -1
                registers[args[0]]=operand(args[1])+sign*operand(args[2])
            elif op=="cmp":
                if operand(args[0])!="event":
                    raise ValueError(hex(pc))
                value=operand(args[1])
                if lo<=value<=hi and lo<hi:
                    parts=((lo,value-1),(value,value),(value+1,hi))
                    return [row for left,right in parts if left<=right
                            for row in visit(pc,left,right,registers.copy())]
                difference=lo-value
            elif op.startswith(("b","pop")) and op!="bl":
                prefix="pop" if op.startswith("pop") else "bx" if op.startswith("bx") else "b"
                suffix=op[len(prefix):]
                d=difference
                take=not suffix or {"eq":d==0,"ne":d!=0,"hi":d>0,"ls":d<=0,
                                    "cc":d<0,"cs":d>=0}[suffix]
                if take:
                    if prefix!="b":
                        return []
                    pc=int(args[0],16)
                    continue
            else:
                return [(lo,hi,pc,registers["r0"],True)]
            pc+=4
        raise ValueError(f"unbounded tree at {pc:x}")
    return visit(start,0,65535,{"r0":"event","r1":"packet","r2":"size"})


def generate(root):
    app=(root/"app.bin").read_bytes()
    with TemporaryDirectory() as tmp:
        ops=disassemble(app,Path(tmp))
    rows=[]
    for index,entry in enumerate(ROOTS,1):
        for lo,hi,pc,arg,local in walk(app,ops,entry):
            if hi!=lo:
                raise ValueError((index,lo,hi,pc))
            rows.append((index,lo,pc,arg,local))
    with (root/"services.tsv").open("w") as table, (root/"services.inc").open("w") as inc:
        print("tree\tevent\tfirst_effect_or_tail\targument\tlocal",file=table)
        for tree,event,pc,arg,local in sorted(rows):
            print(f"{tree}\t{event:#x}\t{pc:#x}\t{arg}\t{int(local)}",file=table)
            if not local:
                if arg not in ("packet","event",0):
                    raise ValueError(arg)
                form={"packet":"PACKET_ARG","event":"EVENT_ARG",0:"ZERO_ARG"}[arg]
                print(f"    {{ {tree}, {event:#x}, {pc:#x}, {form} }},",file=inc)
    print(len(rows),"SP/CCL message arms")


if __name__=="__main__":
    generate(Path(sys.argv[1]))

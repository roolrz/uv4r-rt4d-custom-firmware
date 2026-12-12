"""Classify control instructions and independently resolve static ARM targets."""
from struct import pack, unpack_from
import re


def cases(pc,word,ops,app,sites,tables):
    op=ops[pc]
    name=op.split()[0]
    cond=word>>28
    def case(kind,arg=0,value=0):
        return pack("<5I",pc,kind,arg,value,cond)
    def target(address):
        dest=unpack_from("<I",app,address-0x10000)[0]
        if address in sites or dest not in sites:
            raise ValueError(f"bad table at {address:x}: {dest:x}")
        return dest
    if (word>>25)&7==5:
        dest=int(op.split()[1],16)
        if dest not in sites:
            raise ValueError(f"unmapped direct branch {pc:x}")
        return "direct",case((word>>24)&1,0,dest)
    if name.startswith(("bx","blx")):
        return "indirect",case(3 if name.startswith("blx") else 2,word&15)
    if name=="ldr" and op.split()[1]=="pc," and "[pc," in op:
        offset=int(op.split("#")[1].rstrip("]"))
        return "vector",case(4,0,target(pc+8+offset))
    if name in ("ldrls","addls") and op.split()[1]=="pc,":
        match=re.fullmatch(r"cmp\s+(\w+), #(\d+)",ops[pc-4])
        # One inline branch table uses a constant in r5, not an immediate.
        if (pc==0x11b94 and ops[pc-4]=="cmp\tr1, r5" and ops[0x11b58]=="mov\tr5, #3"):
            register,n="r1",4
        elif match:
            register,n=match[1],int(match[2])+1
        else:
            raise ValueError(f"unresolved switch at {pc:x}")
        if register!=op.split()[3].strip(","):
            raise ValueError(f"switch register mismatch at {pc:x}")
        if n>256 or pc+4 not in sites:
            raise ValueError(f"bad switch size at {pc:x}")
        rows=[]
        for index in range(n):
            addr=pc+8+index*4
            dest=target(addr) if name=="ldrls" else addr
            if dest not in sites:
                raise ValueError(f"missing switch destination {dest:x}")
            tables.append(f"{pc:#x}\t{index}\t{addr:#x}\t{dest:#x}\t{pc+4:#x}")
            rows.append(case(5 if name=="ldrls" else 6,word&15,(index<<24)|dest))
        return "pointer-table" if name=="ldrls" else "branch-table",b"".join(rows)
    if name=="mov" and op.endswith("lr, pc"):
        return "pc-read",case(7)
    if name=="add" and ", pc," in op:
        return "pc-read",case(8,(word>>12)&15,int(op.split("#")[1]) if "#" in op else 0xffffffff)
    if name=="mrs":
        return "status-read",case(9 if "CPSR" in op else 10,(word>>12)&15)
    if name=="msr":
        if "#" in op:
            return "status-write",case(11,15,int(op.split("#")[1]))
        return "status-write",case(11 if "CPSR" in op else 12,word&15)
    if name=="subs" and op.endswith("pc, lr, #4"):
        return "irq-return",case(13)
    if name=="ldm" and op.endswith("pc}^"):
        return "restore",case(14)
    if name in ("mrc","mcr","udf"):
        return "trap",case(16 if name=="udf" else 15,int("cr7, cr0, {4}" in op))
    return None

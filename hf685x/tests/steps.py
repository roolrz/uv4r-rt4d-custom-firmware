"""Offline ARM926 register differential. Only accept the known local image."""
from hashlib import sha256
from pathlib import Path
from struct import pack, unpack_from
import subprocess
import sys
from tempfile import TemporaryDirectory
import re

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from tools.recover import BASE,START,classify,disassemble
from tools.simulate import run
from control import cases
from collections import Counter


def verify(elf,host,binary,control):
    app=binary.read_bytes()
    if sha256(app).hexdigest()!="56aec0c49ac8a8c8948eb9f0bc787fafee15a2efd57e26d3135dbe6a5267891f":
        raise ValueError("unknown application")
    symbols=subprocess.check_output(["arm-none-eabi-nm",elf],text=True)
    capture=int(re.search(r"^([0-9a-f]+) T capture$",symbols,re.M)[1],16)
    with TemporaryDirectory() as tmp:
        folder=Path(tmp)
        ops=disassemble(app,folder)
        sites=classify(app,ops)[0]
        sites.update(range(BASE,BASE+32,4))
        sites.update(range(BASE+64,0x101d8,4))
        sites.update(range(0x101dc,START,4))
        probes=[]
        memory=relocated=0
        transfers=bytearray()
        classes={}
        tables=["site\tindex\tentry\ttarget\tdefault_path"]
        for pc in sorted(sites):
            word=unpack_from("<I",app,pc-BASE)[0]
            checked=cases(pc,word,ops,app,sites,tables)
            if checked:
                classes[pc],encoded=checked
                transfers.extend(encoded)
                continue
            classes[pc]="register"
            op=ops[pc].split()[0]
            original=word
            if op.startswith(("ldr","str","ldm","stm","push","pop")):
                if (word>>16)&15==15:
                    if (word>>12)&15==15:
                        raise ValueError(ops[pc])
                    if word&0x0f7f0000!=0x051f0000:
                        raise ValueError(ops[pc])
                    spare=1 if (word>>12)&15==0 else 0
                    word=(word&~0xf0000)|(spare<<16)
                    classes[pc]="literal"
                    relocated+=1
                elif (word>>25)&7==4 and word&(1<<22):
                    raise ValueError(f"unhandled {pc:x} {ops[pc]}")
                else:
                    classes[pc]="memory"
                    memory+=1
            elif op.startswith(("bx","blx","msr","mrs","mcr","mrc","udf")) or re.search(r"\bpc\b",ops[pc]):
                raise ValueError(f"unhandled {pc:x} {ops[pc]}")
            elif word>>26&3:
                raise ValueError(f"unexpected register instruction {pc:x}")
            probes.append((pc,word,original))
        counts=Counter(classes.values())
        if len(sites)!=161422 or set(classes)!=set(sites) or len(probes)!=counts["register"]+counts["memory"]+counts["literal"]:
            raise ValueError("instruction coverage mismatch")
        subprocess.run([control],input=transfers,check=True)
        direct=counts["direct"]
        print(f"{direct} direct targets mapped, {len(probes)-memory-relocated} register, "
              f"{memory} memory, {relocated} relocated literal sites")
        # Keep each temporary buffer below 16 MiB, within branch range.
        for i in range(0,len(probes),14000):
            chunk=probes[i:i+14000]
            data=bytearray()
            for j,(pc,word,original) in enumerate(chunk):
                offset=capture-(0x500000+j*1112+16)
                if offset%4 or not -(1<<25)<=offset<1<<25:
                    raise ValueError("probe placement")
                data.extend(pack("<6I",0xe8907fff,word,0xea000000|((offset>>2)&0xffffff),pc,original,capture))
            path=folder/"checks.bin"
            with path.open("wb") as output:
                subprocess.run([host],input=data,stdout=output,check=True)
                output.write(bytes(16))
            if path.stat().st_size!=1112*len(chunk)+16:
                raise ValueError("incomplete probe generation")
            out=run(elf,binary,path)
            if out!=[f"{len(chunk):08x} sites verified","done"]:
                raise ValueError(out[:2])
        (binary.parent/"switches.tsv").write_text("\n".join(tables)+"\n")
        with (binary.parent/"steps.tsv").open("w") as out:
            print("pc\tkind\tcheck",file=out)
            for pc,kind in classes.items():
                method="qemu" if kind in ("register","memory","literal") else "model"
                print(hex(pc),kind,method,sep="\t",file=out)
        print(counts)
        print(f"{len(probes)*16} ARM/C register, memory and NZCVQ comparisons OK")


if __name__=="__main__":
    verify(*map(Path,sys.argv[1:]))

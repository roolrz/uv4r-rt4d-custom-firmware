"""Compare AT business logic with the original ARM dispatcher in QEMU only."""
from pathlib import Path
import subprocess
from struct import pack_into
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from tools.simulate import run

SERVICES = {
    0xa09fc:"alloc", 0xa0a6c:"free", 0x40678:"quiet", 0x5e850:"channel",
    0x66b78:"contact", 0x57fa0:"dest", 0x57fd0:"kind", 0x57fe8:"valid",
    0x57d4c:"self", 0x72c90:"query", 0x4d320:"tx", 0x7eb60:"post",
    0x7fb6c:"create", 0x7fbb8:"start", 0x7fbe4:"stop", 0x57d74:"wake",
    0x9e4dc:"delay", 0xa1834:"yield", 0x48438:"clear",
}


def check(elf, app):
    lines = subprocess.check_output(["arm-none-eabi-nm",elf],text=True).splitlines()
    symbols = {s[2]:int(s[0],16) for line in lines if len(s:=line.split())==3 and s[1]=="T"}
    image = bytearray(app.read_bytes())
    services = SERVICES
    if elf.name not in ("at-oracle.elf", "book-oracle.elf"):
        services = {int(symbol[12:],16):symbol[4:] for symbol in symbols
                    if symbol.startswith("arm_service_")}
        if not services:
            raise ValueError("No ARM service stubs")
    for pc,name in services.items():
        if elf.name=="book-oracle.elf" and name in {
            "channel","contact","dest","kind","valid","self","query"
        }:
            continue
        delta = symbols["arm_"+name]-pc-8
        if delta%4 or not -(1<<25)<=delta<(1<<25):
            raise ValueError(name)
        pack_into("<I",image,pc-0x10000,0xea000000|((delta>>2)&0xffffff))
    with TemporaryDirectory() as tmp:
        path=Path(tmp)/"at.raw"
        path.write_bytes(image)
        print(*run(elf,path,timeout=360 if elf.name=="session-oracle.elf" else 30),sep="\n")


if __name__=="__main__":
    check(*map(Path,sys.argv[1:]))

"""Compare service initialization on two disposable ARM images."""
from pathlib import Path
from struct import pack_into
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from tools.simulate import run


def exercise(elf, binary, path, chain=False):
    symbols = subprocess.check_output(["arm-none-eabi-nm",elf],text=True)
    addresses = {s[2]:int(s[0],16) for line in symbols.splitlines()
                 if len(s:=line.split())==3 and s[1]=="T"}
    image = bytearray(binary.read_bytes())
    service = [(0x8e54c,"flash_mock"),(0x9d794,"setting_mock"),
                       (0xa09fc,"allocate_mock"),(0x4d260,"output_mock"),
                       (0x9d83c,"unexpected"),(0x276e8,"unexpected")]
    environment = [(0x9dc68,"read_mock"),(0x9c74c,"mark_mock"),(0x9c980,"large_mock"),
                   (0x9dd18,"lock_mock"),(0x9dd28,"unlock_mock"),(0x9dd34,"log_mock"),
                   (0x9c870,"lookup_mock")]
    if chain:
        environment=[(0x8e54c,"physical_mock")]+environment[1:-1]
    for site,name in (environment if "read_mock" in addresses else service):
        delta = addresses[name]-site-8
        if delta%4 or not -(1<<25)<=delta<(1<<25):
            raise ValueError(site)
        pack_into("<I",image,site-0x10000,0xea000000|((delta>>2)&0xffffff))
    path.write_bytes(image)
    return run(elf,path)


if __name__=="__main__":
    elf,stock,research=map(Path,sys.argv[1:])
    with TemporaryDirectory() as tmp:
        path=Path(tmp)/"test.bin"
        raw=Path(tmp)/"port.bin"
        subprocess.run(["arm-none-eabi-objcopy","-O","binary",research,raw],check=True)
        lines=exercise(elf,stock,path)
        if lines!=exercise(elf,raw,path):
            raise SystemExit("service data traces differ")
        print(*lines,sep="\n")
        if elf.name=="environment.elf":
            lines=exercise(elf,stock,path,True)
            if lines!=exercise(elf,raw,path,True):
                raise SystemExit("environment lookup traces differ")
            print(*lines,sep="\n")

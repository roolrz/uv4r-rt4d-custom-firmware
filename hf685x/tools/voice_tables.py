"""Emit only numeric constants required by the native fixed/voice models."""
from hashlib import sha256
from pathlib import Path
from struct import unpack_from
import sys

app = Path(sys.argv[1]).read_bytes()
if sha256(app).hexdigest() != "56aec0c49ac8a8c8948eb9f0bc787fafee15a2efd57e26d3135dbe6a5267891f":
    raise SystemExit("unexpected application")
with Path(sys.argv[2]).open("w") as out:
    print('#include "voice_tables.h"',file=out)
    for addr,name,fmt,n in [
        (0xc1014,"voice_gain_curve","h",4), (0xc0c00,"voice_wave","h",514),
        (0xd1714,"voice_parity_masks","H",12), (0xc1034,"byte_weight","B",256),
        (0xc148c,"voice_payload_bits","B",7), (0xd172c,"voice_puncture_positions","h",6),
        (0xd1738,"voice_sync","h",5), (0xd1744,"voice_fallback","h",4),
    ]:
        ty = {"B":"uint8_t", "h":"int16_t", "H":"uint16_t"}[fmt]
        values = unpack_from(f"<{n}{fmt}",app,addr-0x10000)
        print(f"const {ty} {name}[{n}] = {{",file=out)
        for i in range(0,n,12):
            print("    "+", ".join(map(str,values[i:i+12]))+",",file=out)
        print("};",file=out)

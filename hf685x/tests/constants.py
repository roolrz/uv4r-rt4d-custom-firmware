"""Check that C data loads the exact little-endian image, excluding instructions."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.recover import BASE, classify, disassemble

exe, binary = map(Path, sys.argv[1:])
app = binary.read_bytes()
with TemporaryDirectory() as temp:
    code, _ = classify(app, disassemble(app, Path(temp)))
expected = bytearray(app)
expected[:32] = bytes(32)
expected[64:0x1d8] = bytes(0x1d8-64)
expected[0x1dc:0x220] = bytes(0x220-0x1dc)
for pc in code:
    expected[pc-BASE:pc-BASE+4] = bytes(4)
if subprocess.check_output([exe]) != expected:
    raise SystemExit("C constants differ from the application data")
print("C constants match all non-instruction bytes")

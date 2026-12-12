"""Link-time companion: recreate the fixed-layout FM100B container offline."""
from hashlib import sha256
from pathlib import Path
from struct import pack
import sys
from zlib import crc32

from .unpack import SIZE, KNOWN, crc16, fnv1a, parse


def encode(data):
    if len(data) % 32:
        raise ValueError("unaligned records")
    output = bytearray()
    for i in range(0, len(data), 32):
        record = data[i:i+32]
        output.extend(record)
        output.extend(pack(">H", crc16(record)))
    return output


def build(app, prefix):
    if len(app) != 0x15d7c8 or len(prefix) != 76:
        raise ValueError("unexpected FM100B application or metadata length")
    packed = app + bytes([255]) * 8
    header = prefix + pack("<4I", crc32(packed), fnv1a(app), len(app), len(packed))
    header += pack("<I", crc32(header))
    body = encode(packed + bytes([255]) * 16)
    image = bytes(body.ljust(SIZE - 102, b"\xff") + encode(header))
    if sha256(image).hexdigest() != KNOWN:
        raise ValueError("reproduction differs from stock, refusing to emit an update")
    if parse(image) != (app, header):
        raise ValueError("container round trip failed")
    return image


if __name__ == "__main__":
    app, metadata, destination = map(Path, sys.argv[1:])
    result = build(app.read_bytes(), bytes.fromhex(metadata.read_text()))
    destination.write_bytes(result)
    print(f"{sha256(result).hexdigest()}  {destination}")

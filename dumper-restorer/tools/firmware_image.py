"""Read and validate DM-UV4R application Intel HEX images."""

from pathlib import Path
import struct

FLASH_BASE = 0x08000000
APP_BASE = 0x08002800
SRAM_START = 0x20000000
SRAM_END = 0x2000C000
FACTORY_HEX = Path(__file__).resolve().parents[1] / "factory/firmware.hex"


def read_image(path):
    upper_address = 0
    segments = []
    eof = False
    for number, line in enumerate(path.read_text(encoding="ascii").splitlines(), 1):
        if eof or not line.startswith(":"):
            raise ValueError(f"invalid Intel HEX record on line {number}")
        record = bytes.fromhex(line[1:])
        if len(record) < 5 or len(record) != record[0] + 5 or sum(record) % 256:
            raise ValueError(f"bad length or checksum on line {number}")
        offset = int.from_bytes(record[1:3], "big")
        kind = record[3]
        data = record[4:-1]
        if kind == 0:
            segments.append((upper_address + offset, data))
        elif kind == 4 and offset == 0 and len(data) == 2:
            upper_address = int.from_bytes(data, "big") << 16
        elif kind == 5 and offset == 0 and len(data) == 4:
            continue  # A Cortex-M reset loads its address from the vector table.
        elif kind == 1 and offset == 0 and not data:
            eof = True
        else:
            raise ValueError(f"unexpected Intel HEX record on line {number}")

    if not eof or not segments:
        raise ValueError("the input must contain an application image and an EOF record")
    image = bytearray()
    for address, data in sorted(segments):
        if address != APP_BASE + len(image):
            raise ValueError("expected contiguous application data starting at 0x08002800")
        image.extend(data)
    if len(image) < 8:
        raise ValueError("the application vector table is missing")
    stack, reset = struct.unpack_from("<II", image)
    if (stack % 8 or not SRAM_START < stack <= SRAM_END or not (reset & 1)
            or not APP_BASE <= (reset & ~1) < APP_BASE + len(image)):
        raise ValueError("invalid initial stack pointer or Thumb reset vector")
    return image, stack, reset

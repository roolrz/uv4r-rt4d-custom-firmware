"""Read the local V1.0.16 PE as bytes. Do not execute it or access a radio."""
import argparse
from hashlib import sha256
from pathlib import Path
from struct import unpack_from

from .unpack import KNOWN, SIZE, UPDATE, parse, partition_table

TOOL = "eff763d4cd2e825be82edfffe293ddd020f986ac4d85f2f63f1c875e7410d05a"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("tool", type=Path)
    args = parser.parse_args()
    data = args.image.read_bytes()
    exe = args.tool.read_bytes()
    if sha256(data).hexdigest() != KNOWN or sha256(exe).hexdigest() != TOOL:
        parser.error("addresses are valid only for the documented BIN and EXE pair")
    app, _ = parse(data)
    # EraseFlashId array from the .NET static initializer, 373-sector branch.
    # Interpret standard sector and block sizes as a model, not a readback.
    sizes = {0x20: 4096, 0xd8: 65536}
    cursor = UPDATE
    counts = dict.fromkeys(sizes, 0)
    for entry in unpack_from("<43I", exe, 0x21ba0):
        start, tag = entry >> 8, entry & 255
        if start != cursor or start % sizes[tag]:
            raise ValueError(f"non-contiguous or unaligned range at {start:#x}")
        counts[tag] += 1
        cursor += sizes[tag]
    if cursor != UPDATE + SIZE:
        raise ValueError("erase and write ranges disagree")
    print(f"Model: {counts[0x20]} x 4 KiB + {counts[0xd8]} x 64 KiB")
    print(f"Erase and write span [{UPDATE:#x},{cursor:#x})")
    for label, start, length in partition_table(app):
        overlap = max(0, min(cursor, start+length) - max(UPDATE, start))
        print(f"{label}: overlap {overlap:#x} / {length:#x}")
        if label == "Application":
            print(f"Beyond listed application: {cursor-start-length:#x} bytes")
    print("The module bootloader and actual hardware boundaries are unverified.")


if __name__ == "__main__":
    main()

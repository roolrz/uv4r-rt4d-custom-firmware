"""Strict offline parser for FM100B uncompressed 373-sector RBL updates."""
import argparse
from hashlib import sha256
from pathlib import Path
from struct import unpack_from
from zlib import crc32

BASE = 0x10000
UPDATE = 0x11000
SIZE = 373 * 4096
KNOWN = "f8f84eaf8779fad28914204d75732bb48390aec57679a91f61129420d75d7c01"


def crc16(data):
    value = 0xffff
    for byte in data:
        value ^= byte << 8
        for _ in range(8):
            value = ((value << 1) ^ (0x8005 if value & 0x8000 else 0)) & 0xffff
    return value


def fnv1a(data):
    value = 0x811c9dc5
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value


def records(data, start, length):
    result = bytearray()
    for pos in range(start, start + length, 34):
        block = data[pos:pos + 32]
        if crc16(block) != int.from_bytes(data[pos + 32:pos + 34], "big"):
            raise ValueError(f"record CRC16 at file offset {pos:#x}")
        result.extend(block)
    return bytes(result)


def parse(data):
    if len(data) != SIZE:
        raise ValueError("expected exactly 373 sectors")
    tail = SIZE - 3 * 34
    header = records(data, tail, 102)
    checksum, digest, raw, packed, hcrc = unpack_from("<5I", header, 76)
    if crc32(header[:92]) != hcrc:
        raise ValueError("header CRC32")
    if header[:8] != b"RBL\0" + bytes(4) or header[12:16] != b"app\0":
        raise ValueError("unsupported partition or encoding")
    end = ((packed + 31) // 32) * 34
    if not 0 < raw <= packed or end > tail:
        raise ValueError("invalid lengths")
    if data[end:tail] != b"\xff" * (tail - end):
        raise ValueError("unexpected data in erased gap")
    body = records(data, 0, end)
    if body[packed:] != b"\xff" * (len(body) - packed):
        raise ValueError("record padding")
    if crc32(body[:packed]) != checksum:
        raise ValueError("payload CRC32")
    if fnv1a(body[:raw]) != digest:
        raise ValueError("application FNV-1a")
    return body[:raw], header


def partition_table(app):
    """Only call for the known image. This table is not the erase plan."""
    for offset in range(0x149de0, 0x149e30, 20):
        _, name, start, size, _ = unpack_from("<5I", app, offset)
        label = app[name-BASE:].split(b"\0", 1)[0].decode("ascii")
        yield label, start, size


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--out", type=Path, help="new directory for local analysis only")
    args = parser.parse_args()
    data = args.image.read_bytes()
    try:
        app, header = parse(data)
    except ValueError as error:
        parser.error(str(error))
    digest = sha256(data).hexdigest()
    print(f"SHA256 {digest}  known 1.2.0.32: {digest == KNOWN}")
    print(f"PC CRC {crc32(data) ^ 0xffffffff:08x}  app SHA256 {sha256(app).hexdigest()}")
    print("RBL CRC32, FNV-1a, raw size, packed size, header CRC32")
    print(" ".join(f"{v:#x}" for v in unpack_from("<5I", header, 76)))
    if digest == KNOWN:
        for label, start, size in partition_table(app):
            print(f"embedded table: {label:12} [{start:#x},{start+size:#x})")
        print(f"updater range [{UPDATE:#x},{UPDATE+SIZE:#x}) differs from embedded table")
    if args.out:
        args.out.mkdir(parents=True, exist_ok=False)
        (args.out / "app.bin").write_bytes(app)
        (args.out / "rbl.bin").write_bytes(header)


if __name__ == "__main__":
    main()

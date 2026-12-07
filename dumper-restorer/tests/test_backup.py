import contextlib
from concurrent.futures import ThreadPoolExecutor
import io
import json
import os
import socket
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import backup


def hex_contents(path, base):
    result = bytearray()
    upper = 0
    for line in path.read_text().splitlines():
        record = bytes.fromhex(line[1:])
        assert sum(record) % 256 == 0 and len(record) == record[0] + 5
        if record[3] == 4:
            upper = int.from_bytes(record[4:6], "big") << 16
        elif record[3] == 0:
            assert upper + int.from_bytes(record[1:3], "big") == base + len(result)
            result.extend(record[4:-1])
        else:
            assert record[3] == 1
    return result


def serve_cps(connection, resume):
    with connection.makefile("rb") as stream:
        assert stream.read(5) == bytes.fromhex("34 00 00 10 44")
        connection.sendall(b"\x06")
        for attempt, block in enumerate((0, 1) if resume else (0, 0, 1)):
            header = bytes([0x52, 0, block])
            assert stream.read(4) == header + bytes([sum(header) & 255])
            reply = header + bytes([block + 1]) * 1024
            checksum = sum(reply) & 255
            if attempt == 0 and not resume:
                checksum ^= 1
            connection.sendall(reply + bytes([checksum]))


with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    with subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as device:
        reader = backup.Reader(device.stdout.fileno(), device.stdin.fileno())
        packet = backup.HEADER.pack(b"DMU1", 0, 0, 0, 0)
        device.stdin.write(b"garbage" + packet + bytes(4))
        device.stdin.flush()
        rejected = device.stdout.read(16)
        assert backup.HEADER.unpack(rejected[:12]) == (b"DMB1", 0, 0, 0, 4)
        assert backup.WORD.unpack(rejected[12:])[0] == zlib.crc32(rejected[:12])
        assert reader.request(2, 0x20027, 21) == bytes(range(0x29, 0x29 + 21))
        output = root / "capture"
        with contextlib.redirect_stdout(io.StringIO()):
            assert backup.backup(reader, output, False) == 0
            manifest = json.loads((output / "backup.json").read_text())
            for region, name in enumerate(backup.NAMES, start=1):
                path = output / name
                data = path.read_bytes()
                assert len(data) == manifest["device"]["sizes"][name]
                assert data == bytes((offset + region) % 256 for offset in range(len(data)))
                assert backup.sha256_file(path) == manifest["files"][name]["sha256"]
            spi = output / backup.NAMES[1]
            spi.with_suffix(".part").write_bytes(spi.read_bytes()[:1024])
            spi.unlink()
            assert backup.backup(reader, output, True) == 0
            assert manifest == json.loads((output / "backup.json").read_text())
        device.stdin.close()

    for resume in (False, True):
        host, device = socket.socketpair()
        cps_file = root / f"stock-spi-{resume}.bin"
        if resume:
            cps_file.with_name(cps_file.name + ".part").write_bytes(bytes([1]) * 1024)
        with host, device, ThreadPoolExecutor() as pool:
            pending = pool.submit(serve_cps, device, resume)
            with contextlib.redirect_stdout(io.StringIO()):
                backup.stock_spi(backup.Reader(host.fileno(), host.fileno()), cps_file, 2048, resume)
            pending.result(timeout=3)
        assert cps_file.read_bytes() == bytes([1]) * 1024 + bytes([2]) * 1024

    with subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          env={**os.environ, "DUMPER_TEST_ROM_FAULT": "1"}) as device:
        reader = backup.Reader(device.stdout.fileno(), device.stdin.fileno())
        try:
            reader.request(3, 0, 32)
        except ValueError as error:
            assert "device could not read" in str(error)
        else:
            raise AssertionError("failed region returned data")
        assert reader.request(4, 511, 1) == bytes([3])
        device.stdin.close()

    # Span a 64 KiB address boundary and leave a tail outside the HEX.
    stock_path = root / "synthetic-app.hex"
    original = bytearray(b"\x5a" * 0x12000)
    struct.pack_into("<II", original, 0, 0x20008000, backup.APP_BASE + 0x201)
    backup.write_hex(stock_path, backup.APP_BASE, original)
    image = bytearray([0xa5]) * (256 * 1024)
    start = backup.APP_OFFSET
    end = start + len(original)
    image[:8] = b"\x00\xc0\x00\x20\x09\x00\x00\x08"
    image[start:end] = original
    dumper_path = Path(sys.argv[1]).with_name("dmuv4r-dumper.bin")
    stub = dumper_path.read_bytes()
    assert 8 <= len(stub) <= backup.SECTOR
    raw_file = root / "raw.bin"
    image[start:start + backup.SECTOR] = stub.ljust(backup.SECTOR, b"\xff")
    raw_file.write_bytes(image)
    sector = root / "sector"
    backup.merge(raw_file, stock_path, dumper_path, sector, "sector")
    rebuilt = (sector / "mcu-rebuilt.bin").read_bytes()
    assert rebuilt[:start] == image[:start] and rebuilt[start:end] == original and rebuilt[end:] == image[end:]
    assert hex_contents(sector / "mcu-rebuilt.hex", backup.FLASH_BASE) == rebuilt
    assert hex_contents(sector / "restore-app.hex", backup.APP_BASE) == original[:backup.SECTOR]
    image[start + backup.SECTOR] ^= 1
    raw_file.write_bytes(image)
    try:
        backup.merge(raw_file, stock_path, dumper_path, root / "rejected", "sector")
    except ValueError as error:
        assert "untouched application bytes" in str(error)
    else:
        raise AssertionError("merge accepted a mismatched or overwritten donor")

    image[start + backup.SECTOR:] = bytes(len(image) - start - backup.SECTOR)
    raw_file.write_bytes(image)
    full = root / "stock-updater"
    backup.merge(raw_file, stock_path, dumper_path, full, "stock-updater")
    assert hex_contents(full / "mcu-rebuilt.hex", backup.FLASH_BASE) == rebuilt[:end]
    assert hex_contents(full / "restore-app.hex", backup.APP_BASE) == original
    assert not (full / "mcu-rebuilt.bin").exists()
    assert json.loads((full / "merge.json").read_text())["uncertain_tail"]["bytes"] == len(image) - end

print("Dumper UART frames, full capture, resume, sector merge and uncertain-tail handling OK")

#!/usr/bin/env python3
"""Read a DM-UV4R dumper over UART or reconstruct main Flash offline."""

import argparse
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import select
import struct
import sys
try:
    import termios
    TERMIOS_ERROR = termios.error
except ImportError:  # Windows
    termios = None
    TERMIOS_ERROR = OSError
import time
import zlib

from firmware_image import APP_BASE, FACTORY_HEX, FLASH_BASE, read_image

HEADER = struct.Struct("<4sIHBB")
WORD = struct.Struct("<I")
INFO = struct.Struct("<8I")
BLOCK = 1024
SECTOR = 2048
APP_OFFSET = APP_BASE - FLASH_BASE
NAMES = ("mcu-flash.bin", "spi-nor.bin", "at32-boot-memory.bin", "at32-user-data.bin")
STATUS = {1: "bad request", 2: "range unavailable", 3: "device could not read", 4: "request CRC mismatch"}


def sha256_file(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def write_json(path, value):
    temp = path.with_suffix(".tmp")
    temp.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")
    temp.replace(path)


class Reader:
    def __init__(self, rx, tx, flush=lambda: None):
        self.rx = rx
        self.tx = tx
        self.flush = flush

    def read_available(self, timeout):
        if not select.select([self.rx], [], [], timeout)[0]:
            return b""
        data = os.read(self.rx, 4096)
        if not data:
            raise OSError("serial link closed")
        return data

    def read_exact(self, size, deadline):
        result = bytearray()
        while len(result) < size:
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([self.rx], [], [], remaining)[0]:
                raise TimeoutError("timeout waiting for dumper")
            block = os.read(self.rx, size - len(result))
            if not block:
                raise OSError("serial link closed")
            result.extend(block)
        return bytes(result)

    def send(self, packet, deadline):
        view = memoryview(packet)
        while view:
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([], [self.tx], [], remaining)[1]:
                raise TimeoutError("timeout sending serial request")
            written = os.write(self.tx, view)
            if not written:
                raise OSError("serial link closed")
            view = view[written:]

    def request(self, region, offset=0, size=0):
        request = HEADER.pack(b"DMU1", offset, size, region, 0)
        packet = request + WORD.pack(zlib.crc32(request))
        for attempt in range(3):
            try:
                self.flush()
                deadline = time.monotonic() + 2
                self.send(packet, deadline)
                header = self.read_exact(HEADER.size, deadline)
                magic, returned_offset, length, returned_region, status = HEADER.unpack(header)
                if (magic, returned_offset, returned_region) != (b"DMB1", offset, region) or length > BLOCK:
                    raise ValueError("response header mismatch")
                body = self.read_exact(length + WORD.size, deadline)
                if zlib.crc32(header + body[:length]) != WORD.unpack_from(body, length)[0]:
                    raise ValueError("response CRC mismatch")
                if status:
                    raise ValueError(STATUS.get(status, f"device status {status}"))
                if length != (size if region else INFO.size):
                    raise ValueError("response length mismatch")
                return body[:length]
            except (TimeoutError, ValueError) as error:
                if attempt == 2:
                    raise ValueError(f"region {region} at 0x{offset:08x}: {error}") from error
                time.sleep(0.15)


def backup(reader, output, resume):
    sizes_and_id = INFO.unpack(reader.request(0))
    sizes, jedec, uid_words = sizes_and_id[:4], sizes_and_id[4], sizes_and_id[5:]
    main, nor, boot, user = sizes
    if (main not in (0, 65536, 131072, 262144) or nor not in (0, *(1 << n for n in range(20, 27)))
            or boot != 20480 or user != 512):
        raise ValueError(f"unexpected memory geometry {sizes}")
    identity = {"uid": struct.pack("<3I", *uid_words).hex(), "jedec": f"{jedec:06x}",
                "sizes": dict(zip(NAMES, sizes))}
    output.mkdir(parents=True, exist_ok=resume)
    manifest = output / "backup.json"
    results = {}
    if resume:
        previous = json.loads(manifest.read_text()) if manifest.is_file() else {}
        if previous.get("device") != identity:
            raise ValueError("backup directory belongs to a different device or has no manifest")
        if identity["uid"] in ("00" * 12, "ff" * 12):
            raise ValueError("cannot verify the identity of the device for resume")
        results = previous.get("files", {})
    write_json(manifest, {"device": identity, "files": results})
    for region, (name, size) in enumerate(zip(NAMES, sizes), start=1):
        destination = output / name
        partial = destination.with_suffix(".part")
        try:
            if not size:
                raise ValueError("device did not identify this memory")
            if destination.exists():
                if destination.stat().st_size != size:
                    raise ValueError("existing backup has the wrong size")
            else:
                starting = partial.stat().st_size if partial.exists() else 0
                if starting > size or (starting != size and starting % BLOCK):
                    raise ValueError("partial file has a non-block-aligned length")
                last_report = 0.0
                with partial.open("ab") as stream:
                    for offset in range(starting, size, BLOCK):
                        block = reader.request(region, offset, min(BLOCK, size - offset))
                        stream.write(block)
                        now = time.monotonic()
                        if now - last_report >= 2 or offset + len(block) == size:
                            print(f"{name} {offset + len(block):,}/{size:,} B", flush=True)
                            last_report = now
                    stream.flush()
                    os.fsync(stream.fileno())
                partial.rename(destination)
            sha = sha256_file(destination)
            previous_sha = results.get(name, {}).get("sha256")
            if previous_sha is not None and sha != previous_sha:
                raise ValueError("existing backup does not match its recorded SHA-256")
            results[name] = {"bytes": size, "sha256": sha}
        except (OSError, ValueError) as error:
            results.setdefault(name, {}).update(error=str(error))
            print(f"{name}: {error}", file=sys.stderr)
        write_json(manifest, {"device": identity, "files": results})
    return 0 if all("error" not in result for result in results.values()) else 1


class PySerialReader(Reader):
    """Windows fallback backed by pyserial when POSIX termios is unavailable."""

    def __init__(self, ser):
        super().__init__(None, None, ser.reset_input_buffer)
        self._ser = ser

    def read_available(self, timeout):
        self._ser.timeout = max(0.0, timeout)
        data = self._ser.read(4096 if self._ser.in_waiting else 1)
        if data and self._ser.in_waiting:
            data += self._ser.read(min(4096 - len(data), self._ser.in_waiting))
        return bytes(data)

    def read_exact(self, size, deadline):
        result = bytearray()
        while len(result) < size:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError("timeout waiting for dumper")
            self._ser.timeout = remaining
            block = self._ser.read(size - len(result))
            if not block:
                raise TimeoutError("timeout waiting for dumper")
            result.extend(block)
        return bytes(result)

    def send(self, packet, deadline):
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError("timeout sending serial request")
        self._ser.write_timeout = remaining
        try:
            written = self._ser.write(packet)
            self._ser.flush()
        except OSError as error:
            if type(error).__name__ == "SerialTimeoutException":
                raise TimeoutError("timeout sending serial request") from error
            raise
        if written != len(packet):
            raise TimeoutError("timeout sending serial request")


@contextmanager
def open_serial(port):
    if termios is None:
        try:
            import serial as pyserial
        except ImportError as exc:
            raise OSError("Windows serial access requires pyserial (run: pip install pyserial)") from exc
        with pyserial.Serial(port, 115200, bytesize=8, parity="N", stopbits=1, timeout=0) as ser:
            ser.reset_input_buffer()
            yield PySerialReader(ser)
        return
    fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        original = termios.tcgetattr(fd)
        # Apply binary 115200 8N1 in one change, without inheriting flow
        # control or pending line discipline flags from the previous session.
        control = original[6].copy()
        control[termios.VMIN] = 1
        control[termios.VTIME] = 0
        flags = termios.CS8 | termios.CREAD | termios.CLOCAL
        serial = [0, 0, flags, 0, termios.B115200, termios.B115200, control]
        termios.tcsetattr(fd, termios.TCSAFLUSH, serial)
        try:
            yield Reader(fd, fd, lambda: termios.tcflush(fd, termios.TCIFLUSH))
        finally:
            termios.tcsetattr(fd, termios.TCSANOW, original)
    finally:
        os.close(fd)


def cps_request(reader, header, size):
    packet = header + bytes([sum(header) & 255])
    reader.flush()
    deadline = time.monotonic() + 2
    reader.send(packet, deadline)
    return reader.read_exact(size, deadline)


def cps_read_block(reader, offset):
    header = struct.pack(">BH", 0x52, offset // BLOCK)
    for attempt in range(3):
        try:
            reply = cps_request(reader, header, BLOCK + 4)
            if reply[:3] != header or (sum(reply[:-1]) & 255) != reply[-1]:
                raise ValueError("CPS header or checksum mismatch")
            return reply[3:-1]
        except (TimeoutError, ValueError) as error:
            if attempt == 2:
                raise ValueError(f"SPI offset 0x{offset:08x}: {error}") from error
            time.sleep(0.15)


def stock_spi(reader, output, size, resume=False):
    """Read the requested range through the stock application's ordinary CPS session."""
    if output.exists():
        raise FileExistsError(output)
    if cps_request(reader, b"\x34\x00\x00\x10", 1) != b"\x06":
        raise ValueError("normal CPS mode did not acknowledge; power on normally and try again")
    output.parent.mkdir(parents=True, exist_ok=True)
    partial = output.with_name(output.name + ".part")
    with partial.open("r+b" if resume else "xb") as stream:
        start = 0
        if resume:
            start = stream.seek(0, os.SEEK_END)
            if start > size or start % BLOCK:
                raise ValueError("partial SPI dump length does not match the requested range")
            if start:
                for offset in sorted({0, start - BLOCK}):
                    stream.seek(offset)
                    if stream.read(BLOCK) != cps_read_block(reader, offset):
                        raise ValueError(f"partial SPI dump does not match the radio at 0x{offset:08x}")
            stream.seek(start)
        last_report = 0.0
        for offset in range(start, size, BLOCK):
            stream.write(cps_read_block(reader, offset))
            now = time.monotonic()
            if now - last_report >= 2 or offset + BLOCK == size:
                print(f"SPI NOR {offset + BLOCK:,}/{size:,} B", flush=True)
                last_report = now
        stream.flush()
        os.fsync(stream.fileno())
    partial.rename(output)
    print(f"SHA-256 {sha256_file(output)}  {output}")


def hex_record(address, kind, payload=b""):
    record = struct.pack(">BHB", len(payload), address, kind) + payload
    return ":" + (record + bytes([-sum(record) & 0xff])).hex().upper() + "\n"


def write_hex(path, address, image):
    upper = -1
    with path.open("x", encoding="ascii", newline="\n") as out:
        for offset in range(0, len(image), 16):
            current = address + offset
            if current >> 16 != upper:
                upper = current >> 16
                out.write(hex_record(0, 4, struct.pack(">H", upper)))
            out.write(hex_record(current & 0xffff, 0, image[offset:offset + 16]))
        out.write(hex_record(0, 1))


def merge(raw_path, stock_path, installed_path, output, method):
    raw = bytearray(raw_path.read_bytes())
    stock, _, _ = read_image(stock_path)
    installed = installed_path.read_bytes()
    app_end = APP_OFFSET + len(stock)
    if len(raw) != 256 * 1024 or app_end > len(raw) or not 8 <= len(installed) <= SECTOR:
        raise ValueError("unexpected MCU size, stock application or installed dumper length")
    if raw[APP_OFFSET:APP_OFFSET + len(installed)] != installed:
        raise ValueError("raw MCU dump does not contain the supplied dumper at 0x08002800")
    if len(set(raw[:APP_OFFSET])) == 1:
        raise ValueError("the captured radio bootloader region is blank or unreadable")
    if method == "sector":
        overlay = SECTOR
        end = len(raw)
        if raw[APP_OFFSET + overlay:app_end] != stock[overlay:]:
            raise ValueError("untouched application bytes do not match the stock HEX; wrong donor or wider erase")
    else:
        overlay = len(stock)
        end = app_end
    raw[APP_OFFSET:APP_OFFSET + overlay] = stock[:overlay]
    output.mkdir(parents=True)
    write_hex(output / "mcu-rebuilt.hex", FLASH_BASE, raw[:end])
    write_hex(output / "restore-app.hex", APP_BASE, stock[:overlay])
    if end == len(raw):
        (output / "mcu-rebuilt.bin").write_bytes(raw)
    write_json(output / "merge.json", {"method": method, "capture_sha256": sha256_file(raw_path),
        "stock_hex_sha256": sha256_file(stock_path), "dumper_sha256": sha256_file(installed_path),
        "replaced": {"start": hex(APP_BASE), "bytes": overlay},
        "uncertain_tail": None if end == len(raw) else {"start": hex(FLASH_BASE + end), "bytes": len(raw) - end}})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_subparsers(dest="action", required=True)
    read = actions.add_parser("read", help="extract the readable Flash regions over UART")
    read.add_argument("--port", required=True)
    read.add_argument("--output", type=Path, required=True)
    read.add_argument("--resume", action="store_true")
    stock = actions.add_parser("stock-spi", help="read SPI NOR through normal stock CPS mode")
    stock.add_argument("--port", required=True)
    stock.add_argument("--output", type=Path, required=True)
    stock.add_argument("--mib", type=int, choices=(1, 2, 4, 8, 16, 32, 64), required=True)
    stock.add_argument("--resume", action="store_true")
    rebuild = actions.add_parser("merge", help="rebuild the main Flash from a capture and the stock HEX")
    rebuild.add_argument("--raw", type=Path, required=True)
    rebuild.add_argument("--stock", type=Path, default=FACTORY_HEX)
    rebuild.add_argument("--dumper", type=Path,
                         default=Path(__file__).resolve().parents[1] / "build/dmuv4r-dumper.bin")
    rebuild.add_argument("--method", choices=("sector", "stock-updater"), required=True)
    rebuild.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        if args.action == "read":
            with open_serial(args.port) as reader:
                return backup(reader, args.output, args.resume)
        if args.action == "stock-spi":
            with open_serial(args.port) as reader:
                stock_spi(reader, args.output, args.mib * 1024 * 1024, args.resume)
            return 0
        merge(args.raw, args.stock, args.dumper, args.output, args.method)
        return 0
    except (OSError, ValueError, TERMIOS_ERROR) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    sys.exit(main())

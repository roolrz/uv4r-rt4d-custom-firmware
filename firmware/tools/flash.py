#!/usr/bin/env python3
"""Package and install the DM-UV4R application using its V3.16 PTT bootloader."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import sys
from tempfile import NamedTemporaryFile
import time

PROJECT = Path(__file__).resolve().parents[1]
DUMPER_RESTORER = PROJECT.parent / "dumper-restorer"
sys.path.insert(0, str(DUMPER_RESTORER / "tools"))

from backup import open_serial, sha256_file
from firmware_image import APP_BASE, FACTORY_HEX, SRAM_END, read_image

BLOCK_SIZE = 1024
BLOCK_COUNT = 246
APP_SIZE = BLOCK_COUNT * BLOCK_SIZE
FACTORY_END = 0x08028758
FACTORY_SHA256 = "f79644198cad6059144df035f39418b2b359d6db3d959c60a93527c2be7de7d3"
FACTORY_RESOURCES = 0x08023FDC
PACKAGE_NAME = "dmuv4r-panel-ptt-app.bin"

CONNECT = bytes.fromhex("39 33 05 10 c7")
ERASE_APP = bytes.fromhex("39 33 05 55 0c")
ACK = b"\x06"
NAK = b"\xff"
HANDSHAKE_RESTARTS = 8


class InitialHandshakeFailure(RuntimeError):
    """No CONNECT has been acknowledged on this port."""


class UnexpectedReply(RuntimeError):
    def __init__(self, label, reply):
        self.reply = reply
        super().__init__(f"{label}: expected ACK 06, received {reply.hex(' ') or 'no byte'}")


def expected_payload(build):
    stock, _, _ = read_image(FACTORY_HEX)
    if len(stock) != FACTORY_END - APP_BASE or sha256(stock).hexdigest() != FACTORY_SHA256:
        raise ValueError("firmware.hex does not match the stock DM-UV4R V3.16 application")

    application, stack, _ = read_image(build / "dmuv4r-dev.hex")
    if stack >= SRAM_END:
        raise ValueError("initial stack pointer is outside the range accepted by the radio bootloader")
    if APP_BASE + len(application) > FACTORY_RESOURCES:
        raise ValueError(f"application overlaps the stock resources at 0x{FACTORY_RESOURCES:08X}")
    if application != (build / "dmuv4r-dev-app.bin").read_bytes():
        raise ValueError("compiled HEX and BIN differ; rebuild the application")

    return bytes(application + stock[len(application):]).ljust(APP_SIZE, b"\x00")


def verify_spi_backup():
    directory = DUMPER_RESTORER / "radio-backup"
    backup = directory / "spi-nor.bin"
    with (directory / "spi-nor.json").open(encoding="utf-8") as stream:
        manifest = json.load(stream)
    if (
        not isinstance(manifest, dict)
        or manifest.get("file") != backup.name
        or manifest.get("bytes") != 16 * 1024 * 1024
        or backup.stat().st_size != manifest["bytes"]
        or sha256_file(backup) != manifest.get("sha256")
    ):
        raise ValueError(f"SPI NOR backup does not match {directory / 'spi-nor.json'}")


def write_package(path, payload):
    stream = NamedTemporaryFile(dir=path.parent, prefix=f".{path.name}.", delete=False)
    temporary = Path(stream.name)
    try:
        with stream:
            stream.write(payload)
        temporary.replace(path)
    finally:
        temporary.unlink(missing_ok=True)


def block_frame(payload, offset):
    # The V3.16 wire offset wraps at 64 KiB. The radio consumes blocks in order.
    frame = b"\x57" + (offset & 0xFFFF).to_bytes(2, "big") + payload[offset:offset + BLOCK_SIZE]
    return frame + bytes([(sum(frame) + 0x46) & 0xFF])


def exchange(reader, frame, label, reply_timeout):
    try:
        reader.send(frame, time.monotonic() + 3)
        response = reader.read_exact(1, time.monotonic() + reply_timeout)
    except TimeoutError as error:
        raise RuntimeError(f"{label}: serial timeout") from error
    except OSError as error:
        raise RuntimeError(f"{label}: {error}") from error
    if response != ACK:
        raise UnexpectedReply(label, response)


def handshake(reader, pause=time.sleep, report=print):
    acknowledged = 0
    restarts = 0
    saw_ack = False
    try:
        # Let bytes already in flight when the port was opened reach the input queue.
        pause(0.05)
        while acknowledged < 3:
            # Only clear input before CONNECT. A fast ACK may arrive as send() returns.
            reader.flush()
            try:
                exchange(reader, CONNECT, f"PTT handshake {acknowledged + 1}/3", 3)
            except UnexpectedReply as error:
                if error.reply != NAK:
                    raise
                if restarts >= HANDSHAKE_RESTARTS:
                    raise InitialHandshakeFailure(f"{error} after {restarts} handshake restarts") from error
                # The stock connect handler resets its frame counter without touching Flash.
                restarts += 1
                report(f"{error}. Restarting handshake ({restarts}/{HANDSHAKE_RESTARTS}).")
                pause(0.15)
                acknowledged = 0
            else:
                saw_ack = True
                acknowledged += 1
                pause(0.05)
    except (RuntimeError, OSError) as error:
        retryable = not saw_ack and (isinstance(error, InitialHandshakeFailure) or
                                     isinstance(error.__cause__, TimeoutError))
        failure = InitialHandshakeFailure if retryable else RuntimeError
        raise failure(
            f"{error}. No erase command was sent. Release PTT after entering upgrade mode and check the serial port."
        ) from error
    report("PTT handshake acknowledged 3/3")


def run_ptt(port, payload=None, report=print, pause=time.sleep):
    for attempt in range(2):
        with open_serial(port) as reader:
            try:
                if payload is None:
                    return handshake(reader, pause=pause, report=report)
                return install(reader, payload, pause=pause, report=report)
            except InitialHandshakeFailure as error:
                if attempt:
                    raise
                report(f"{error} Closing and reopening {port} once.")
        pause(0.5)


def install(reader, payload, pause=time.sleep, report=print):
    if len(payload) != APP_SIZE:
        raise ValueError(f"PTT package must contain exactly {APP_SIZE:,} bytes")

    handshake(reader, pause=pause, report=report)
    try:
        report(f"Erasing application Flash 0x{APP_BASE:08X}–0x{APP_BASE + APP_SIZE - 1:08X}")
        exchange(reader, ERASE_APP, "Application erase", 45)
        # The bootloader sends ACK after completing each erase or block write.
        for index in range(1, BLOCK_COUNT + 1):
            offset = (index - 1) * BLOCK_SIZE
            exchange(reader, block_frame(payload, offset), f"Application block {index}/{BLOCK_COUNT}", 4)
            if index == 1 or index % 32 == 0 or index == BLOCK_COUNT:
                report(f"Write blocks acknowledged: {index}/{BLOCK_COUNT}")
    except RuntimeError as error:
        raise RuntimeError(f"{error}. Re-enter PTT upgrade mode and restart from block 1.") from error


def progress(message):
    print(message, flush=True)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=PROJECT / "build", metavar="DIR",
                        help="directory with the compiled HEX, BIN and PTT package")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("pack", help="assemble the PTT package offline")
    commands.add_parser("verify", help="compare the PTT package with the build and factory image")
    probe = commands.add_parser("probe", help="check the PTT handshake only")
    flash = commands.add_parser("flash", help="erase and write the application area over the programming port")
    for serial_command in (probe, flash):
        serial_command.add_argument("--port", required=True, help="serial device, for example /dev/cu.usbserial-2010")
    args = parser.parse_args(argv)

    if args.command == "probe":
        run_ptt(args.port, report=progress)
        return

    package = args.build / PACKAGE_NAME
    payload = expected_payload(args.build)
    if args.command == "pack":
        write_package(package, payload)
    elif package.read_bytes() != payload:
        raise ValueError(f"{package} differs from the verified build; run pack again")

    progress(f"{package.resolve()}  {len(payload):,} bytes  SHA-256 {sha256(payload).hexdigest()}")
    if args.command == "flash":
        verify_spi_backup()
        run_ptt(args.port, payload, report=progress)
        progress("Transfer complete. Release PTT and power on normally to verify startup.")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, RuntimeError, OSError) as error:
        print(f"ptt: {error}", file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        print("\nptt: interrupted. If erase started, re-enter PTT upgrade mode before retrying.", file=sys.stderr)
        sys.exit(130)

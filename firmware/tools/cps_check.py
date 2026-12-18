#!/usr/bin/env python3
"""Read-only Web CPS link test. No retries, writes or channel data logging."""
import argparse
from pathlib import Path
import struct
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "dumper-restorer" / "tools"))
from backup import open_serial

HELLO = bytes.fromhex("34 00 00 10 44")
VERSION = bytes.fromhex("34 55 56 11 f0")
COUNTERS = bytes.fromhex("34 55 56 13 f2")
EXIT = bytes.fromhex("34 00 00 ee 22")
FIELDS = ("rx_bytes", "blocks", "errors", "partial", "tx_fail", "overrun", "line_error",
          "ring_full", "peak", "copy_overlaps", "copy_peak")


def exchange(link, frame, size):
    link.send(frame, time.monotonic() + 1)
    data = bytearray()
    while len(data) < size:
        chunk = link.read_available(1.5)
        if not chunk:
            raise TimeoutError(f"no further response ({len(data)}/{size} bytes)")
        data.extend(chunk)
        if data[0] == 0x4a:
            raise ValueError("CPS rejected request, check firmware version")
    if len(data) != size:
        raise ValueError(f"extra response bytes ({len(data)}/{size})")
    return data


def checked(frame, prefix):
    if not frame.startswith(prefix) or (sum(frame[:-1]) & 255) != frame[-1]:
        raise ValueError("wrong reply header or checksum")


def stats(link):
    data = exchange(link, COUNTERS, 49)
    checked(data, b"UVRX")
    return dict(zip(FIELDS, struct.unpack_from("<11I", data, 4)))


def check(link, rounds, burst):
    if link.read_available(0.15):
        raise ValueError("unexpected idle traffic, check CPS mode and reconnect the adapter")
    if exchange(link, HELLO, 1) != b"\x06":
        raise ValueError("handshake failed")
    try:
        info = exchange(link, VERSION, 7)
        checked(info, b"UV4R")
        if info[4] not in (1, 2):
            raise ValueError("Unsupported Web CPS version")
        print("Connected, diagnostics only. Initial counters", stats(link), flush=True)
        try:
            if burst:
                # Similar to the wire time of a 1 KiB write, but only version queries.
                frames = exchange(link, VERSION * 200, 7 * 200)
                if frames != info * 200:
                    raise ValueError("inconsistent version replies")
                print("200/200 version replies in one burst", flush=True)
            for n in range(rounds):
                start = time.monotonic()
                for block in (*range(8, 12), *range(16, 64)):
                    header = bytes((0x52, 0, block))
                    try:
                        reply = exchange(link, header + bytes([sum(header) & 255]), 1028)
                        checked(reply, header)
                    except (ValueError, TimeoutError) as exc:
                        raise ValueError(f"block {block}: {exc}") from exc
                print(f"Round {n+1}: 52/52 blocks verified in {time.monotonic()-start:.2f}s", flush=True)
        finally:
            failed = sys.exc_info()[0] is not None
            try:
                print("Final counters", stats(link), flush=True)
            except (ValueError, TimeoutError) as exc:
                print("Counters unavailable:", exc, file=sys.stderr)
                if not failed:
                    raise
    finally:
        link.send(EXIT, time.monotonic() + 1)
        time.sleep(0.05)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--rounds", type=int, default=1)
    parser.add_argument("--burst", action="store_true", help="also send 200 consecutive version queries")
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    try:
        with open_serial(args.port) as link:
            check(link, args.rounds, args.burst)
    except (OSError, ValueError) as exc:
        sys.exit(f"CPS: {exc}")


if __name__ == "__main__":
    main()

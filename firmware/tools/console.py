#!/usr/bin/env python3
"""Connect to the DM-UV4R application console at 115200 8N1."""

import argparse
from pathlib import Path
import sys
from time import monotonic, sleep

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "dumper-restorer" / "tools"))
from backup import open_serial


BANNER = b"DM-UV4R CONSOLE 1\r\n> "
PROMPT = b"> "
BYE = b"OK bye\r\n"


def receive(reader, ends, deadline, waiting_for_console=False):
    data = bytearray()
    while True:
        remaining = deadline - monotonic()
        if remaining <= 0:
            raise TimeoutError("open Tools > Serial console on the radio" if waiting_for_console else
                               "timed out waiting for a console reply")
        block = reader.read_available(remaining)
        if not block:
            raise TimeoutError("open Tools > Serial console on the radio" if waiting_for_console else
                               "timed out waiting for a console reply")
        data.extend(block)
        if waiting_for_console:
            if BANNER in data:
                return BANNER
            data = data[-len(BANNER):]
        elif BYE in data and BYE in ends:
            return bytes(data[:data.index(BYE) + len(BYE)])
        elif data.endswith(PROMPT) and PROMPT in ends:
            return bytes(data[:-len(PROMPT)])
        elif len(data) > 12288:
            raise ValueError("console reply exceeds 12 KiB")


def request(reader, command):
    encoded = command.strip().encode("ascii")
    if len(encoded) > 99 or any(byte != 9 and not 32 <= byte <= 126 for byte in encoded):
        raise ValueError("use one printable ASCII command of up to 99 characters")
    deadline = monotonic() + 5
    reader.send(encoded + b"\r", deadline)
    return receive(reader, (PROMPT, BYE), deadline)


def execute(reader, command):
    reply = request(reader, command)
    sys.stdout.write(reply.decode("ascii", errors="replace").replace("\r\n", "\n"))
    sys.stdout.flush()
    return reply.endswith(BYE), reply.startswith(b"ERR ")


def watch(reader, seconds):
    end = monotonic() + seconds
    lost = 0
    while seconds == 0 or monotonic() < end:
        lines = request(reader, "hf trace").decode("ascii").splitlines()
        if not lines or not lines[-1].startswith("OK LOST="):
            raise ValueError("unexpected trace reply: " + " ".join(lines))
        current = int(lines[-1].split("=")[1])
        if current != lost:
            print(f"Trace overwrites since clear: {current}", file=sys.stderr, flush=True)
            lost = current
        for line in lines[:-1]:
            tag, stamp, direction, data = line.split()
            frame = bytes.fromhex(data)
            if (tag != "HF" or direction not in ("TX", "RX") or len(frame) < 9 or
                    frame[0] != 0x68 or frame[-1] != 0x10 or
                    int.from_bytes(frame[6:8], "big") != len(frame) - 9):
                raise ValueError("malformed trace: " + line)
            print(f"{int(stamp):10d} ms {direction} CMD={frame[1]:02X} DIR={frame[2]:02X} "
                  f"STATUS={frame[3]:02X} LEN={len(frame)-9} DATA={data[16:-2]} FRAME={data}", flush=True)
        if len(lines) == 1:
            sleep(0.08)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("-c", "--command", action="append", help="send one command, repeat for multiple commands")
    parser.add_argument("--attach", action="store_true", help="reconnect to an already open console")
    parser.add_argument("--watch", type=int, metavar="SECONDS", help="decode HF frames after commands, 0 until Ctrl-C")
    args = parser.parse_args()
    if args.watch is not None and args.watch < 0:
        parser.error("--watch requires a nonnegative duration")

    with open_serial(args.port) as reader:
        if args.attach:
            reader.flush()
            # Cancel an incomplete command before reconnecting.
            reader.send(bytes([21]), monotonic() + 2)
            receive(reader, (PROMPT,), monotonic() + 2)
        else:
            print("Waiting for Tools > Serial console on the radio", file=sys.stderr, flush=True)
            receive(reader, (BANNER,), monotonic() + 45, waiting_for_console=True)
        if args.command:
            for command in args.command:
                done, error = execute(reader, command)
                if error or done:
                    return int(error)
        if args.watch is not None:
            watch(reader, args.watch)
            return 0
        if args.command:
            return 0
        while True:
            try:
                command = input("dmuv4r> ")
            except EOFError:
                return 0
            done, _ = execute(reader, command)
            if done:
                return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, TimeoutError, ValueError) as error:
        sys.exit(str(error))
    except KeyboardInterrupt:
        sys.exit(130)

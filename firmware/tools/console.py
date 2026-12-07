#!/usr/bin/env python3
"""Connect to the DM-UV4R application console at 115200 8N1."""

import argparse
import os
from pathlib import Path
import select
import sys
from time import monotonic

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "dumper-restorer" / "tools"))
from backup import open_serial


BANNER = b"DM-UV4R CONSOLE 1\r\n> "
PROMPT = b"> "
BYE = b"OK bye\r\n"


def receive(fd, ends, deadline, waiting_for_console=False):
    data = bytearray()
    while True:
        remaining = deadline - monotonic()
        if remaining <= 0 or not select.select([fd], [], [], remaining)[0]:
            raise TimeoutError("open Tools > Serial console on the radio" if waiting_for_console else
                               "timed out waiting for a console reply")
        block = os.read(fd, 512)
        if not block:
            raise OSError("serial link closed")
        data.extend(block)
        if waiting_for_console:
            if BANNER in data:
                return BANNER
            data = data[-len(BANNER):]
        elif BYE in data and BYE in ends:
            return bytes(data[:data.index(BYE) + len(BYE)])
        elif data.endswith(PROMPT) and PROMPT in ends:
            return bytes(data[:-len(PROMPT)])
        elif len(data) > 8192:
            raise ValueError("console reply exceeds 8 KiB")


def execute(reader, command):
    encoded = command.strip().encode("ascii")
    if len(encoded) > 79 or any(byte != 9 and not 32 <= byte <= 126 for byte in encoded):
        raise ValueError("use one printable ASCII command of up to 79 characters")
    deadline = monotonic() + 5
    reader.send(encoded + b"\r", deadline)
    reply = receive(reader.rx, (PROMPT, BYE), deadline)
    sys.stdout.write(reply.decode("ascii", errors="replace").replace("\r\n", "\n"))
    sys.stdout.flush()
    return reply.endswith(BYE), reply.startswith(b"ERR ")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("-c", "--command", action="append", help="send one command, repeat for multiple commands")
    args = parser.parse_args()

    with open_serial(args.port) as reader:
        print("Waiting for Tools > Serial console on the radio", file=sys.stderr, flush=True)
        receive(reader.rx, (BANNER,), monotonic() + 45, waiting_for_console=True)
        if args.command:
            for command in args.command:
                done, error = execute(reader, command)
                if error or done:
                    return int(error)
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

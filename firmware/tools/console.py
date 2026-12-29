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
            raise TimeoutError("open Settings > Serial console on the radio" if waiting_for_console else
                               "timed out waiting for a console reply")
        block = reader.read_available(remaining)
        if not block:
            raise TimeoutError("open Settings > Serial console on the radio" if waiting_for_console else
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


FLASH_WAIT = b"WAIT HF MENU 2s 20s\r\n"
BRIDGE_CLOSED = b"OK HF BRIDGE CLOSED\r\n> "
BRIDGE_BANNERS = {
    "hf bridge lab": b"OK HF BRIDGE LAB 115200\r\n",
    "hf bridge flash": b"OK HF BRIDGE FLASH 115200\r\n",
    "hf bridge rx": b"OK HF BRIDGE RX 115200\r\n",
}


def bridge_banner(command):
    return BRIDGE_BANNERS.get(" ".join(command.split()))


def bridge_reply(reader, banner, deadline):
    # The first modem byte can arrive in the same USB transfer as the banner.
    # Read exactly to CRLF. Even a prompt or Ctrl-C in the binary is data.
    line = bytearray()
    waiting = banner == BRIDGE_BANNERS["hf bridge flash"]
    while len(line) < 128:
        line.extend(reader.read_exact(1, deadline))
        if line.endswith(b"\r\n"):
            if waiting and line == FLASH_WAIT:
                print("Hold the four-dot MENU key for 2 s within 20 s. BACK cancels.",
                      file=sys.stderr, flush=True)
                deadline = monotonic() + 23
                waiting = False
                line.clear()
                continue
            if line == banner and waiting:
                raise ValueError("older firmware entered raw mode without confirmation. "
                                 "Hold BACK for 2 s to exit and update the MCU.")
            if line == banner:
                return bytes(line)
            if line.startswith(b"ERR "):
                receive(reader, (PROMPT,), deadline)
                return bytes(line)
            break
    raise ValueError(f"unexpected HF bridge response {bytes(line[:96])!r}, check the radio display")


def request(reader, command):
    encoded = command.strip().encode("ascii")
    if len(encoded) > 99 or any(byte != 9 and not 32 <= byte <= 126 for byte in encoded):
        raise ValueError("use one printable ASCII command of up to 99 characters")
    deadline = monotonic() + 5
    reader.send(encoded + b"\r", deadline)
    banner = bridge_banner(command)
    if banner:
        return bridge_reply(reader, banner, deadline)
    return receive(reader, (PROMPT, BYE), deadline)


def execute(reader, command):
    reply = request(reader, command)
    sys.stdout.write(reply.decode("ascii", errors="replace").replace("\r\n", "\n"))
    sys.stdout.flush()
    return reply.endswith(BYE) or reply == bridge_banner(command), reply.startswith(b"ERR ")


def check_bridge(reader, *, lab=False):
    """Connect only, with no erase, write, baud switch or in-band exit."""
    command = "hf bridge lab" if lab else "hf bridge flash"
    reply = request(reader, command)
    if reply != BRIDGE_BANNERS[command]:
        raise ValueError(reply.decode("ascii", errors="replace").strip())
    print("Testing HF link. Waiting for automatic return to the console.", flush=True)
    connect = bytes.fromhex("01 e0 fc 01 00")
    ack = bytes.fromhex("04 0e 05 01 e0 fc 01 00")
    deadline = monotonic() + 1.0
    cadence = 0.004 if lab else 0.008
    received = bytearray()
    while monotonic() < deadline:
        reader.send(connect, deadline)
        interval = min(deadline, monotonic() + cadence)
        while (remaining := interval - monotonic()) > 0:
            block = reader.read_available(remaining)
            if not block:
                break
            received.extend(block)
            if ack in received or BRIDGE_CLOSED in received:
                break
        if ack in received or BRIDGE_CLOSED in received:
            break
    acknowledged = ack in received
    if acknowledged:
        print("HF BOOT ACK " + ack.hex().upper(), flush=True)
    deadline = monotonic() + 5
    while BRIDGE_CLOSED not in received:
        remaining = deadline - monotonic()
        block = reader.read_available(remaining) if remaining > 0 else b""
        if not block:
            raise TimeoutError("no automatic console return, check the radio display")
        received.extend(block)
    if not acknowledged:
        raise TimeoutError(f"no HF loader ACK before timeout, first 32: {received[:32].hex()}")
    print("HF bridge closed")
    return 0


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


def resync(reader):
    # Ctrl-U cancels a partial command. In discard mode it is ignored, and
    # only CR clears the bad line. Consume both prompts on a clean console.
    clean = b"\r\n> > "
    discarded = b"ERR invalid or overlong input\r\n> "
    lost = b"ERR UART input lost; send newline to resync\r\n> "
    for attempt in range(2):
        deadline = monotonic() + 2
        reader.send(b"\x15\r", deadline)
        reply = bytearray()
        while len(reply) < 128:
            reply.extend(reader.read_exact(1, deadline))
            if reply in (clean, discarded):
                return
            if reply == lost and attempt == 0:
                break
        else:
            raise ValueError(f"unexpected console resync response {bytes(reply[:96])!r}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("-c", "--command", action="append", help="send one command, repeat for multiple commands")
    parser.add_argument("--attach", action="store_true", help="reconnect to an already open console")
    checks = parser.add_mutually_exclusive_group()
    checks.add_argument("--check-lab", action="store_true",
                        help="test loader connection without MENU on the temporary HF lab build")
    checks.add_argument("--check-bridge", action="store_true",
                        help="enter the HF bridge and send only loader connection requests")
    parser.add_argument("--watch", type=int, metavar="SECONDS", help="decode HF frames after commands, 0 until Ctrl-C")
    args = parser.parse_args()
    if (args.check_lab or args.check_bridge) and (args.command or args.watch is not None):
        parser.error("bridge checks cannot be combined with -c or --watch")
    if args.watch is not None and args.watch < 0:
        parser.error("--watch requires a nonnegative duration")

    for index, command in enumerate(args.command or ()):
        if bridge_banner(command) and (index + 1 < len(args.command) or args.watch is not None):
            parser.error("raw HF bridge must be the last command and cannot be combined with --watch")

    with open_serial(args.port) as reader:
        if args.attach:
            reader.flush()
            resync(reader)
        else:
            print("Waiting for Settings > Serial console on the radio", file=sys.stderr, flush=True)
            receive(reader, (BANNER,), monotonic() + 45, waiting_for_console=True)
        if args.check_bridge or args.check_lab:
            return check_bridge(reader, lab=args.check_lab)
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

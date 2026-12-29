"""Passive POSIX capture of the HF reader stream at 115200 8N1."""
import argparse
import fcntl
import io
import json
import os
from pathlib import Path
import select
import sys
import termios
import time
from contextlib import contextmanager

from receive import DATA, ERROR, HEADER, BLOCK, PROFILES, WireError, record, save


class Reader:
    def __init__(self, fd, timeout):
        self.fd = fd
        self.timeout = timeout
        self.buffer = bytearray()

    def read(self, n):
        if self.buffer:
            part = bytes(self.buffer[:n])
            del self.buffer[:n]
            return part
        if not select.select([self.fd], [], [], self.timeout)[0]:
            raise TimeoutError('UART idle timeout')
        chunk = os.read(self.fd, n)
        if not chunk:
            raise EOFError('UART closed')
        return chunk


def align(reader, timeout):
    """Ignore preamble or a partial first pass. Never skip bytes after lock."""
    buf = bytearray()
    boot = b'\r\nHKLFBOOT......\r\n[ARM ANOMALY][2]\r\n' * 3
    recent = b''
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        block = reader.read(4096)
        recent += block
        if boot in recent:
            raise ValueError('HF reports repeated ARM ANOMALY [2] during boot, no reader capture')
        recent = recent[-len(boot):]
        buf.extend(block)
        while True:
            start = buf.find(b'HF')
            if start < 0:
                del buf[:-1]
                break
            del buf[:start]
            if len(buf) < HEADER.size:
                break
            tag, jedec, _, pos = HEADER.unpack_from(buf)
            if tag == ERROR:
                if len(buf) < HEADER.size + 4:
                    break
                try:
                    record(io.BytesIO(buf))
                except WireError:
                    # Embedded HFX1 text or noise, not a valid stop report.
                    pass
            if tag == DATA and not pos and jedec in PROFILES:
                if len(buf) < HEADER.size + BLOCK + 4:
                    break
                try:
                    record(io.BytesIO(buf))
                except WireError:
                    pass
                else:
                    reader.buffer = buf + reader.buffer
                    return
            del buf[:2]
    raise TimeoutError('no complete pass start')


@contextmanager
def passive(port):
    fd = os.open(port, os.O_RDONLY | os.O_NOCTTY | os.O_NONBLOCK)
    old = None
    try:
        if not os.isatty(fd):
            raise ValueError('expected a dedicated UART')
        fcntl.ioctl(fd, termios.TIOCEXCL)
        old = termios.tcgetattr(fd)
        new = termios.tcgetattr(fd)
        new[:6] = [0, 0, termios.CLOCAL | termios.CREAD | termios.CS8, 0,
                   termios.B115200, termios.B115200]
        new[6][termios.VMIN] = 1
        new[6][termios.VTIME] = 0
        termios.tcsetattr(fd, termios.TCSANOW, new)
        yield Reader(fd, 15)
    finally:
        try:
            if old is not None:
                termios.tcsetattr(fd, termios.TCSANOW, old)
        finally:
            os.close(fd)


def progress(number, counter, received, size):
    print(f'Pass {number}/2 (wire {counter})  {received//1024}/{size//1024} KiB',
          file=sys.stderr, flush=True)


def capture(reader, output, restarts=0, report=progress):
    for attempt in range(restarts + 1):
        align(reader, 900)
        try:
            return save(reader, output, progress=report)
        except WireError as error:
            if attempt == restarts:
                raise
            print(f'{error}. Dropping both passes and seeking a fresh pair '
                  f'({attempt+1}/{restarts}).', file=sys.stderr, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', required=True)
    parser.add_argument('--restarts', type=int, choices=range(4), default=0,
                        help='discard incomplete pairs and realign after wire errors')
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    try:
        if args.output.exists():
            parser.error('output already exists')
        with passive(args.port) as reader:
            result = capture(reader, args.output, args.restarts)
    except (OSError, EOFError, ValueError, termios.error) as error:
        parser.exit(1, f'capture failed: {error}\n')
    print(json.dumps(result))


if __name__ == '__main__':
    main()

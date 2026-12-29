"""Decode an HF reader capture. No serial writes and no update protocol."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import zlib

# Independent copy of the capacities observed in the .32 flash profile table.
PROFILES = {0x1c7015: 2, 0x0b4015: 2, 0xc84015: 2, 0xc22315: 2,
            0x1c7016: 4, 0x0b4016: 4, 0x0e4016: 4, 0xc84016: 4,
            0xef4016: 4, 0x204016: 4, 0x0b4017: 8}
HEADER = struct.Struct('<4sIII')
BLOCK = 1024
DATA, END, ERROR = b'HFD1', b'HFE1', b'HFX1'


class WireError(ValueError):
    """A lost frame boundary or invalid checksum. Discard the entire pair."""


def read_exact(stream, size):
    buf = bytearray()
    while len(buf) < size:
        chunk = stream.read(size-len(buf))
        if not chunk:
            raise ValueError('incomplete capture, need two consecutive complete passes')
        buf.extend(chunk)
    return bytes(buf)


def record(stream):
    raw = read_exact(stream, HEADER.size)
    tag, jedec, index, pos = HEADER.unpack(raw)
    if tag not in (DATA, END, ERROR):
        raise WireError('bad frame marker')
    payload = read_exact(stream, BLOCK) if tag == DATA else b''
    crc, = struct.unpack('<I', read_exact(stream, 4))
    if crc != zlib.crc32(raw + payload):
        raise WireError(f'CRC mismatch at {pos:#x}')
    if tag == ERROR:
        raise ValueError(f'device stopped at {pos:#x}, JEDEC {jedec:#08x}')
    if jedec not in PROFILES:
        raise ValueError('unknown flash profile')
    return jedec, index, pos, payload


def receive(stream, progress=None):
    # Start at a frame boundary. A recording starting mid-pass is rejected
    # rather than silently accepting a partial first pass.
    jedec, first, offset, chunk = record(stream)
    if offset or not chunk:
        raise ValueError('expected the first block of a pass')
    size = PROFILES[jedec] << 20
    result = bytearray(size)
    for pass_no in range(2):
        current = (first + pass_no) & 0xffffffff
        for pos in range(0, size, BLOCK):
            if pos or pass_no:
                chip, counter, offset, chunk = record(stream)
                if chip != jedec:
                    raise ValueError('JEDEC ID changed')
                if (counter, offset) != (current, pos) or not chunk:
                    raise WireError(f'missing or out-of-order block at {pos:#x}')
            if not pass_no:
                result[pos:pos+BLOCK] = chunk
            elif result[pos:pos+BLOCK] != chunk:
                raise ValueError(f'repeated read differs at {pos:#x}')
            if progress and (pos + BLOCK) % (256 << 10) == 0:
                progress(pass_no+1, current, pos+BLOCK, size)
        if record(stream) != (jedec, current, size, b''):
            raise ValueError('invalid pass terminator')
    return result, dict(jedec=f'{jedec:#08x}', size=size, passes=[first, current],
                        sha256=hashlib.sha256(result).hexdigest(),
                        source='HF reader, raw physical NOR as observed at collection time',
                        pre_install_verified=False)


def save(stream, output, progress=None):
    # No partial output on ingestion failure. Never overwrite a prior capture.
    raw, manifest = receive(stream, progress)
    output.mkdir(mode=0o700, parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        pending = Path(tmp) / 'pending'
        with pending.open('xb') as file:
            os.fchmod(file.fileno(), 0o600)
            file.write(raw)
            file.flush()
            os.fsync(file.fileno())
        if hashlib.sha256(pending.read_bytes()).hexdigest() != manifest['sha256']:
            raise OSError('saved bytes failed verification')
        with (output/'manifest.json').open('x') as file:
            json.dump(manifest, file, indent=2)
            file.write('\n')
        os.link(pending, output/'nor.bin')
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', help='binary UART recording or - for stdin')
    parser.add_argument('output', type=Path, help='new private directory')
    args = parser.parse_args()
    try:
        if args.capture == '-':
            result = save(sys.stdin.buffer, args.output)
        else:
            path = Path(args.capture)
            if not path.is_file():
                parser.error('expected a regular capture file')
            with path.open('rb') as stream:
                result = save(stream, args.output)
    except (OSError, ValueError) as error:
        parser.exit(1, f'not saved: {error}\n')
    print(json.dumps(result))


if __name__ == '__main__':
    main()

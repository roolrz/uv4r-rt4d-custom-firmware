"""Run the actual ARM binary on a QEMU bus that admits only reads from NOR."""
from pathlib import Path
import json
import random
import struct
import subprocess
import sys
import time
from tempfile import TemporaryDirectory


def qmp(proc, command, **kwargs):
    request = json.dumps(dict(execute=command, arguments=kwargs))
    proc.stdin.write(request + '\n')
    proc.stdin.flush()
    while True:
        line = proc.stdout.readline()
        if not line:
            raise RuntimeError('QEMU monitor closed')
        reply = json.loads(line)
        if 'error' in reply:
            raise ValueError(reply)
        if 'return' in reply:
            return reply['return']


def simulate(build, work, jedec, source):
    image, entry = "reader.bin", 0x10600
    media = work / 'synthetic.bin'
    media.write_bytes(source)
    size = len(source)
    wire_len = 2 * (size // 1024 * 1044 + 20) if size else 20
    cmd = ['qemu-system-arm', '-M', 'versatilepb', '-cpu', 'arm926', '-display', 'none',
           '-qmp', 'stdio', '-monitor', 'none', '-nic', 'none', '-audio', 'none',
           '-serial', 'null', '-kernel', build/'fixture.elf',
           '-device', f'loader,file={build / image},addr={entry:#x},force-raw=on']
    if source:
        cmd += ['-device', f'loader,file={media},addr=0x1000000,force-raw=on']
    for address, value in [(0x500000, jedec), (0x500004, size), (0x500008, wire_len), (0x500020, entry),
                           (0x500024, (build/image).stat().st_size)]:
        cmd += ['-device', f'loader,addr={address:#x},data={value},data-len=4']
    with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as proc:
        def snapshot(address, count):
            target = work / 'snapshot'
            qmp(proc, 'pmemsave', val=address, size=count, filename=str(target))
            return target.read_bytes()
        try:
            if 'QMP' not in proc.stdout.readline():
                raise RuntimeError('no QEMU monitor')
            qmp(proc, 'qmp_capabilities')
            start = time.monotonic()
            while True:
                time.sleep(.1)
                done, count, reads, line, addr = struct.unpack('<5I', snapshot(0x50000c, 20))
                if line:
                    raise ValueError(f'unexpected bus transaction at {addr:#x}, fixture.c:{line}')
                if done:
                    break
                if time.monotonic() - start > 180:
                    raise TimeoutError((count, reads))
            qmp(proc, 'stop')
            if count != wire_len or reads != 2*size:
                raise ValueError('wrong UART or flash length')
            wire = snapshot(0x2000000, count)
            qmp(proc, 'quit')
            proc.wait(timeout=5)
            print(f'{image} {jedec:#08x} NOR reads={reads}, UART bytes={count}', flush=True)
            return wire
        finally:
            if proc.poll() is None:
                proc.kill()


def test_capture(work, jedec, data, wire):
    from io import BytesIO
    from zlib import crc32
    from receive import save

    def reject(damaged, reason):
        path = work/'invalid'
        try:
            save(BytesIO(damaged), path)
        except ValueError as exc:
            if reason not in str(exc) or path.exists():
                raise AssertionError((reason, str(exc), path.exists())) from exc
            return
        raise AssertionError(f'accepted damaged capture: {reason}')

    if not data:
        reject(wire, 'device stopped')
        return
    output = work / f'result-{jedec:x}'
    meta = save(BytesIO(wire), output)
    if (output/'nor.bin').read_bytes() != data or int(meta['jedec'], 0) != jedec:
        raise AssertionError('byte comparison or ID mismatch')
    if len(data) == 2 << 20:
        try:
            save(BytesIO(wire), output)
        except FileExistsError:
            pass
        else:
            raise AssertionError('existing capture overwritten')
        record_size = 1044
        reject(wire[:-1], 'incomplete capture')
        reject(wire[:record_size] + wire[2*record_size:], 'out-of-order')
        reject(wire[:record_size] + wire, 'out-of-order')
        damaged = bytearray(wire)
        second = len(wire)//2
        damaged[second+16] ^= 1
        reject(damaged, 'CRC mismatch')
        # Give the altered payload a matching CRC. Pass comparison must still fail.
        end = second+record_size-4
        struct.pack_into('<I', damaged, end, crc32(damaged[second:end]))
        reject(damaged, 'repeated read differs')
        reject(wire[:second]*2, 'out-of-order')
        print('Truncation, drop, duplicate, CRC, second-pass mismatch, replay and overwrite rejected.')


def main(build):
    build = build.resolve()
    with TemporaryDirectory(dir=build) as tmp:
        for jedec, mib in [(0xffffff, 0), (0xc84015, 2), (0x0b4016, 4), (0x0b4017, 8)]:
            case = Path(tmp) / f'{jedec:x}'
            case.mkdir()
            data = random.Random(jedec).randbytes(mib << 20)
            wire = simulate(build, case, jedec, data)
            test_capture(case, jedec, data, wire)
    print('ARM reader, transaction whitelist and host decoder passed. Synthetic media only.')


if __name__ == '__main__':
    main(Path(sys.argv[1]))

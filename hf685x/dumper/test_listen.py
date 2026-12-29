"""Exercise the serial receiver on a private pseudo-terminal with no hardware."""
import hashlib
import os
from pathlib import Path
import pty
import select
import struct
import tempfile
from threading import Thread
from unittest import TestCase
import zlib

from listen import passive, align
from receive import save


def frame(marker, count, offset, data=b''):
    buf = struct.pack('<4sIII', marker, 0x0b4015, count, offset) + data
    return buf + struct.pack('<I', zlib.crc32(buf))


def stream(data):
    yield b'other UART traffic\nHF'
    yield frame(b'HFD1', 10, 1024, data[1024:2048])
    for seq in (11, 12):
        for index in range(0, len(data), 1024):
            yield frame(b'HFD1', seq, index, data[index:index+1024])
        yield frame(b'HFE1', seq, len(data))


class SerialInput(TestCase):
    def test_passive_capture(self):
        data = hashlib.shake_128(b'private synthetic test').digest(2 << 20)
        master, slave = pty.openpty()
        errors = []
        def write():
            try:
                for chunk in stream(data):
                    while chunk:
                        if not select.select([], [master], [], 3)[1]:
                            raise TimeoutError('receiver stopped')
                        n = os.write(master, chunk[:173])
                        chunk = chunk[n:]
            except Exception as exc:
                errors.append(exc)
        try:
            with tempfile.TemporaryDirectory() as work, passive(os.ttyname(slave)) as reader:
                output = Path(work) / 'capture'
                thread = Thread(target=write, daemon=True)
                thread.start()
                align(reader, 10)
                meta = save(reader, output)
                thread.join(5)
                self.assertFalse(thread.is_alive())
                self.assertEqual(errors, [])
                self.assertEqual(meta['passes'], [11, 12])
                self.assertEqual((output/'nor.bin').read_bytes(), data)
                self.assertFalse(select.select([master], [], [], 0)[0], 'receiver emitted bytes')
        finally:
            os.close(slave)
            os.close(master)

    def test_false_markers_and_stop(self):
        from listen import Reader
        from receive import record
        r = Reader(None, 1)
        r.buffer.extend(b'HFX1'+bytes(16)+frame(b'HFD1', 2, 0, bytes(1024)))
        align(r, 1)
        self.assertEqual(record(r)[:3], (0x0b4015, 2, 0))
        r.buffer.extend(frame(b'HFX1', 0, 128))
        with self.assertRaisesRegex(ValueError, 'device stopped'):
            align(r, 1)

    def test_real_boot_loop_detected_before_frame_lock(self):
        from listen import Reader
        reader = Reader(None, 1)
        reader.buffer.extend(b"?" * 4090 + b"\r\nHKLFBOOT......\r\n[ARM ANOMALY][2]\r\n" * 3)
        with self.assertRaisesRegex(ValueError, "ARM ANOMALY"):
            align(reader, 1)

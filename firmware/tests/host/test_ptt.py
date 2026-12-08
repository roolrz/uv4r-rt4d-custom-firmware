from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import flash as ptt


class Loader:
    def __init__(self, replies=None, pending=b""):
        self.frames = []
        self.replies = {} if replies is None else replies
        self.pending = bytearray(pending)
        self.flush_at = []

    def flush(self):
        self.flush_at.append(len(self.frames))
        self.pending.clear()

    def send(self, frame, deadline):
        self.frames.append(frame)
        reply = self.replies.get(len(self.frames), ptt.ACK)
        if reply is not None:
            self.pending.extend(reply)

    def read_exact(self, size, deadline):
        if size != 1:
            raise AssertionError("expected a one-byte bootloader ACK")
        if not self.pending:
            raise TimeoutError
        reply = bytes(self.pending[:size])
        del self.pending[:size]
        return reply


class PttTest(unittest.TestCase):
    payload = b"".join(bytes([index]) * 1024 for index in range(246))

    def install(self, loader, payload=None):
        ptt.install(loader, self.payload if payload is None else payload, pause=lambda _: None,
                    report=lambda _: None)

    def test_order_offset_wrap_and_payload(self):
        loader = Loader()
        pauses = []
        ptt.install(loader, self.payload, pause=lambda seconds: pauses.append((len(loader.frames), seconds)),
                    report=lambda _: None)
        self.assertEqual(pauses, [(0, 0.05), (1, 0.05), (2, 0.05), (3, 0.05)])
        self.assertEqual(loader.frames[:4], [bytes.fromhex("39 33 05 10 c7")] * 3 +
                                           [bytes.fromhex("39 33 05 55 0c")])
        self.assertEqual(len(loader.frames), 250)
        received = bytearray()
        for index, frame in enumerate(loader.frames[4:]):
            self.assertEqual(len(frame), 1028)
            self.assertEqual(frame[0], 0x57)
            self.assertEqual(int.from_bytes(frame[1:3], "big"), index * 1024 % 65536)
            self.assertEqual(frame[-1], (sum(frame[:-1]) + 0x46) % 256)
            received.extend(frame[3:-1])
        self.assertEqual(received, self.payload)

    def test_non_ack_stops_at_the_failed_erase_or_write(self):
        for failing_frame in (4, 9):
            with self.subTest(failing_frame=failing_frame):
                loader = Loader({failing_frame: b"\xff"})
                with self.assertRaisesRegex(RuntimeError, "expected ACK 06"):
                    self.install(loader)
                self.assertEqual(len(loader.frames), failing_frame)
                self.assertEqual(loader.flush_at, [0, 1, 2])

    def test_six_ff_responses_then_connect_and_flash(self):
        loader = Loader(dict.fromkeys(range(1, 7), b"\xff"))
        self.install(loader)
        self.assertEqual(loader.frames[:10], [ptt.CONNECT] * 9 + [ptt.ERASE_APP])
        self.assertEqual(loader.flush_at, list(range(9)))
        self.assertEqual(len(loader.frames), 256)

    def test_ff_after_two_acks_requires_a_fresh_handshake(self):
        loader = Loader({3: b"\xff"})
        self.install(loader)
        self.assertEqual(loader.frames[:7], [ptt.CONNECT] * 6 + [ptt.ERASE_APP])
        self.assertEqual(loader.flush_at, list(range(6)))

    def test_flushes_stale_input_before_each_connect(self):
        loader = Loader({1: ptt.ACK + b"\x00", 2: ptt.NAK + ptt.ACK,
                         3: ptt.ACK + b"\xe0", 4: ptt.ACK + ptt.NAK}, pending=b"\xff\x00")

        def pause(seconds):
            if not loader.frames or seconds == 0.15:
                loader.pending.extend(b"\xe0")

        ptt.handshake(loader, pause=pause, report=lambda _: None)
        self.assertEqual(loader.frames, [ptt.CONNECT] * 5)
        self.assertEqual(loader.flush_at, list(range(5)))

    def test_persistent_ff_exhausts_restarts_before_erase(self):
        attempts = ptt.HANDSHAKE_RESTARTS + 1
        loader = Loader(dict.fromkeys(range(1, attempts + 1), b"\xff"))
        with self.assertRaisesRegex(RuntimeError, "handshake restarts.*No erase command was sent"):
            self.install(loader)
        self.assertEqual(loader.frames, [ptt.CONNECT] * attempts)

    def test_handshake_timeout_stops_before_erase(self):
        loader = Loader({1: None})
        with self.assertRaisesRegex(RuntimeError, "serial timeout.*No erase command was sent"):
            self.install(loader)
        self.assertEqual(loader.frames, [ptt.CONNECT])

    def test_probe_sends_only_connect_frames(self):
        with patch.object(ptt, "open_serial") as port, patch.object(ptt, "expected_payload") as load_package:
            loader = Loader()
            port.return_value.__enter__.return_value = loader
            ptt.main(["probe", "--port", "/unused"])
            self.assertEqual(loader.frames, [ptt.CONNECT] * 3)
            load_package.assert_not_called()

    def test_e0_stops_before_erase(self):
        loader = Loader({1: b"\xe0"})
        with self.assertRaisesRegex(RuntimeError, "received e0.*No erase command was sent"):
            self.install(loader)
        self.assertEqual(loader.frames, [ptt.CONNECT])

    def test_timeout_during_upload_does_not_retry_a_block(self):
        loader = Loader({9: None})
        with self.assertRaisesRegex(RuntimeError, "Application block 5/246: serial timeout"):
            self.install(loader)
        self.assertEqual(len(loader.frames), 9)

    def test_wrong_size_is_rejected_before_handshake(self):
        loader = Loader()
        with self.assertRaisesRegex(ValueError, "251,904 bytes"):
            self.install(loader, self.payload[:-1])
        self.assertEqual(loader.frames, [])

    def test_flash_does_not_open_serial_with_stale_package(self):
        with TemporaryDirectory() as scratch:
            build = Path(scratch)
            (build / ptt.PACKAGE_NAME).write_bytes(bytes(ptt.APP_SIZE))
            expected = patch.object(ptt, "expected_payload", return_value=self.payload)
            with expected, patch.object(ptt, "open_serial") as serial:
                with self.assertRaisesRegex(ValueError, "differs from the verified build"):
                    ptt.main(["--build", scratch, "flash", "--port", "/unused"])
                serial.assert_not_called()

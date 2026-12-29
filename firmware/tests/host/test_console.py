from contextlib import redirect_stdout, redirect_stderr
from io import StringIO
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import console


class Port:
    def __init__(self, reply, blocks=()):
        self.pending = bytearray(reply)
        self.blocks = iter(blocks)
        self.writes = []

    def send(self, data, deadline):
        self.writes.append(data)

    def read_exact(self, count, deadline):
        if len(self.pending) < count:
            raise TimeoutError()
        data = self.pending[:count]
        del self.pending[:count]
        return data

    def read_available(self, timeout):
        if self.pending:
            return self.read_exact(len(self.pending), None)
        return next(self.blocks, b"")


class Bridge(unittest.TestCase):
    def test_binary_after_banner(self):
        data = b"> \r\nexit\r\x03\x15" + bytes(range(256))
        for cmd, banner in console.BRIDGE_BANNERS.items():
            prefix = console.FLASH_WAIT if cmd == "hf bridge flash" else b""
            port = Port(prefix + banner + data)
            with redirect_stdout(StringIO()), redirect_stderr(StringIO()):
                self.assertEqual(console.execute(port, cmd.replace(" ", "\t ")), (True, False))
            self.assertEqual(port.pending, data)
            self.assertEqual(len(port.writes), 1)

    def test_reconnect_after_discard(self):
        clean = b"\r\n> > "
        discarded = b"ERR invalid or overlong input\r\n> "
        lost = b"ERR UART input lost; send newline to resync\r\n> "
        for data, count in ((clean, 1), (discarded, 1), (lost + discarded, 2)):
            port = Port(data + b"next")
            console.resync(port)
            self.assertEqual(port.writes, [b"\x15\r"] * count)
            self.assertEqual(port.pending, b"next")
        for data in (b"\r\n> ", lost + lost):
            port = Port(data)
            with self.assertRaises(TimeoutError):
                console.resync(port)

    def test_probe(self):
        port = Port(b"OK HF BOOT ACK 040E0501E0FC0100\r\n> ")
        self.assertEqual(console.request(port, "hf bridge probe"), b"OK HF BOOT ACK 040E0501E0FC0100\r\n")

    def test_only_connect(self):
        port = Port(console.FLASH_WAIT + b"OK HF BRIDGE FLASH 115200\r\n",
                    [b"\xff\x04\x0e", bytes.fromhex("05 01 e0 fc 01 00"),
                     b"\r\nOK HF BRIDGE", b" CLOSED\r\n> "])
        with redirect_stdout(StringIO()), redirect_stderr(StringIO()):
            self.assertEqual(console.check_bridge(port), 0)
        self.assertEqual(port.writes, [b"hf bridge flash\r", bytes.fromhex("01 e0 fc 01 00")])

    def test_lab_only_accepts_lab_banner(self):
        port = Port(b"OK HF BRIDGE LAB 115200\r\n",
                    [bytes.fromhex("04 0e 05 01 e0 fc 01 00"), console.BRIDGE_CLOSED])
        with redirect_stdout(StringIO()):
            self.assertEqual(console.check_bridge(port, lab=True), 0)
        self.assertEqual(port.writes, [b"hf bridge lab\r", bytes.fromhex("01 e0 fc 01 00")])
        for reply in (b"ERR usage\r\n> ", console.FLASH_WAIT, b"OK HF BRIDGE LAB 115200",
                      console.BRIDGE_BANNERS["hf bridge flash"], console.BRIDGE_BANNERS["hf bridge rx"]):
            port = Port(reply)
            with self.assertRaises((ValueError, TimeoutError)):
                console.check_bridge(port, lab=True)
            self.assertEqual(port.writes, [b"hf bridge lab\r"])

    def test_pending_and_cancel_send_no_binary(self):
        for end in (b"", b"ERR HF confirmation cancelled or expired\r\n> ", console.FLASH_WAIT):
            port = Port(console.FLASH_WAIT + end)
            with self.assertRaises((ValueError, TimeoutError)), redirect_stderr(StringIO()):
                console.check_bridge(port)
            self.assertEqual(port.writes, [b"hf bridge flash\r"])

    def test_never_connect_without_exact_banner(self):
        for reply in (b"ERR RF busy\r\n> ", b"OK HF BRIDGE RX 115200\r\n", b"OK HF BRIDGE FLASH",
                      console.BRIDGE_BANNERS["hf bridge flash"]):
            port = Port(reply)
            with self.assertRaises((ValueError, TimeoutError)):
                console.check_bridge(port)
            self.assertEqual(port.writes, [b"hf bridge flash\r"])

    def test_no_shell_commands_after_bridge(self):
        for rest in (["-c", "exit"], ["--watch", "1"], ["--check-bridge"]):
            args = ["console", "--port", "mock", "-c", "hf bridge flash"] + rest
            with patch.object(sys, "argv", args), redirect_stderr(StringIO()), self.assertRaises(SystemExit):
                console.main()

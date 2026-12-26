"""Exercise the optional local transport without opening a physical device."""
from contextlib import nullcontext
from http.client import HTTPConnection
from pathlib import Path
import sys
import threading
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import local


def frame(data):
    return data + bytes([sum(data) & 255])


class MockLink:
    version = 1
    def __init__(self):
        self.output = bytearray()
        self.request = bytearray()
        self.writes = 0
        self.closed = 0

    def send(self, part, deadline):
        self.request.extend(part)
        cmd = self.request[0]
        if cmd in (0x90, 0x91, 0x93, 0x94, 0x95) and len(self.request) < 1028:
            return
        data = bytes(self.request)
        self.request.clear()
        assert data == frame(data[:-1])
        if data == local.EXIT:
            self.closed += 1
        elif data == local.VERSION:
            self.output.extend(frame(b'UV4R'+bytes([self.version, 1])))
        elif cmd == 0x52:
            block = bytearray(b'\xff' * 1024)
            if data[2] == 8:
                block[12:14] = b'\xcd\xab'
            self.output.extend(frame(data[:3] + block))
        else:
            if cmd in (0x90, 0x91, 0x93, 0x94, 0x95):
                self.writes += 1
            self.output.append(6)

    def read_available(self, timeout):
        result = self.output[:]
        self.output.clear()
        return result

    def read_exact(self, size, deadline):
        return self.read_available(0)


class TransportTest(unittest.TestCase):
    def setUp(self):
        self.link = MockLink()
        self.port = patch.object(local, 'open_serial', side_effect=lambda _: nullcontext(self.link))
        self.port.start()
        self.addCleanup(self.port.stop)

    def connect(self, readonly=False):
        self.cable = local.Cable('mock', readonly)
        self.assertEqual(self.send(local.HELLO), b'\x06')
        info = self.send(local.VERSION)
        self.assertEqual(info[5], int(not readonly))
        self.assertEqual(info, frame(info[:-1]))

    def send(self, data):
        return self.cable.handle('one', data)

    def read_all(self):
        for i in (*range(8,12), *range(16,64)):
            self.assertEqual(len(self.send(frame(bytes([82,0,i])))),1028)

    def test_readonly_and_isolation(self):
        self.connect(True)
        with self.assertRaises(ValueError):
            self.cable.handle('other',local.EXIT)
        self.read_all()
        with self.assertRaises(ValueError):
            self.send(frame(bytes([52,0,0,18])))
        self.assertEqual(self.link.writes,0)
        self.assertEqual(self.link.closed,1)

    def test_reject_unrelated_commands(self):
        for req in (bytes([82,0,0]),bytes([82,0,12]),bytes([82,0,64]),
                    bytes([52,0,0,18]),bytes.fromhex('39 33 05 55')):
            self.connect()
            with self.assertRaises(ValueError):
                self.send(frame(req))
        self.assertEqual(self.link.writes,0)

    def test_directory(self):
        self.link.version = 2
        self.connect()
        self.read_all()
        for i in (*range(376,584), *range(792,812)):
            self.assertEqual(len(self.send(frame(bytes([82,i>>8,i&255])))),1028)
        for cmd, start in ((0x94,204), (0x95,16)):
            self.send(frame(bytes([52,0,0,18])))
            for i in range(start,start+4):
                self.assertEqual(self.send(frame(bytes([cmd,0,i])+bytes(1024))), b'\x06')
        self.assertEqual(self.link.writes,8)
        self.send(frame(bytes([52,0,0,18])))
        with self.assertRaises(ValueError):
            self.send(frame(bytes([0x95,0,20])+bytes(1024)))

    def test_zones(self):
        self.link.version = 3
        self.connect()
        self.read_all()
        for i in (*range(120,248), *range(376,584), *range(792,812)):
            self.assertEqual(len(self.send(frame(bytes([82,i>>8,i&255])))),1028)
        self.send(frame(bytes([52,0,0,18])))
        for i in range(124,128):
            self.assertEqual(self.send(frame(bytes([0x93,0,i])+bytes(1024))), b'\x06')
        self.assertEqual(self.link.writes,4)
        self.send(frame(bytes([52,0,0,18])))
        with self.assertRaises(ValueError):
            self.send(frame(bytes([0x93,0,128])+bytes(1024)))

    def test_sector_sequence(self):
        self.connect()
        self.read_all()
        self.send(frame(bytes([52,0,0,18])))
        for i in range(44,48):
            self.assertEqual(self.send(frame(bytes([145,0,i])+bytes(1024))),b'\x06')
        self.assertEqual(self.link.writes,4)
        self.send(frame(bytes([52,0,0,18])))
        with self.assertRaises(ValueError):
            self.send(frame(bytes([145,0,1])+bytes(1024)))
        self.assertEqual(self.link.writes,4)

    @patch.object(local, 'serial_ports', return_value=['/dev/cu.test-A','/dev/cu.test-B'])
    def test_port_selection(self, ports):
        cable = local.Cable(None, True)
        a, b = cable.ports()
        for invalid in (None, '/etc/passwd', '/dev/cu.test-C'):
            with self.assertRaises(ValueError):
                cable.handle('one', local.HELLO, invalid)
        local.open_serial.assert_not_called()
        self.assertEqual(cable.handle('one', local.HELLO, b), b'\x06')
        local.open_serial.assert_called_once_with(b)
        with self.assertRaises(ValueError):
            cable.handle('one', local.VERSION, a)
        self.assertTrue(cable.link)
        cable.handle('one', local.EXIT, b)
        ports.return_value = [a]
        with self.assertRaises(ValueError):
            cable.handle('one', local.HELLO, b)
        cable.handle('one', local.HELLO, a)
        local.open_serial.assert_called_with(a)
        cable.close()

    def test_loopback_guards(self):
        with local.create('mock', True) as server:
            thread = threading.Thread(target=server.serve_forever,daemon=True)
            thread.start()
            try:
                for path,origin in [(server.prefix,'https://example.org'),('/','http://'+server.host)]:
                    conn = HTTPConnection(server.host,timeout=2)
                    conn.request('POST',path+'frame',local.HELLO,{'Origin':origin,'X-CPS-Session':'x'*36})
                    self.assertEqual(conn.getresponse().status,403)
                    conn.close()
                self.assertEqual(self.link.output,b'')
            finally:
                server.shutdown()
                thread.join()

    def test_dumper_and_ptt_endpoints(self):
        import struct, zlib
        class MockMaintLink:
            def __init__(self):
                self.replies = bytearray()
                self.ptt_blocks = 0
                self.erased = False
            def read_available(self, timeout):
                return b''
            def flush(self):
                pass
            def send(self, data, deadline):
                if data == bytes.fromhex('39 33 05 10 c7'):
                    self.replies.append(6)
                elif data == bytes.fromhex('39 33 05 55 0c'):
                    self.erased = True
                    self.replies.append(6)
                elif data[0] == 0x57 and len(data) == 1028:
                    self.ptt_blocks += 1
                    self.replies.append(6)
            def read_exact(self, size, deadline):
                out = bytes(self.replies[:size])
                del self.replies[:size]
                return out
            def request(self, region, offset, size):
                if region == 0:
                    return struct.pack('<8I', 262144, 16*1024*1024, 20480, 512, 0xef4018, 1, 2, 3)
                return bytes([region]) * size

        mlink = MockMaintLink()
        with patch.object(local, 'open_serial', side_effect=lambda _: nullcontext(mlink)):
            # Read-only allows dumper, rejects PTT flash
            ro = local.Cable('mock', True)
            ro.handle_dumper('s1', 'dumper-open', b'')
            req = struct.pack('<4sIHBB', b'DMU1', 0, 0, 0, 0)
            info = ro.handle_dumper('s1', 'dumper-req', req + struct.pack('<I', zlib.crc32(req)))
            self.assertEqual(len(info), 32)
            # Bad CRC rejected
            with self.assertRaises(ValueError):
                ro.handle_dumper('s1', 'dumper-req', req + b'\x00\x00\x00\x00')
            ro.handle_dumper('s1', 'dumper-close', b'')
            with self.assertRaises(ValueError):
                ro.handle_ptt('s1', 'ptt-open', b'')

            # Writable cable runs full PTT sequence and rejects out-of-order blocks
            rw = local.Cable('mock', False)
            self.assertEqual(rw.handle_ptt('s2', 'ptt-open', b''), b'\x06')
            self.assertEqual(rw.handle_ptt('s2', 'ptt-erase', b''), b'\x06')
            for i in range(2):
                off = (i * 1024) & 0xFFFF
                body = b'\x57' + off.to_bytes(2, 'big') + bytes(1024)
                blk = body + bytes([(sum(body) + 0x46) & 0xFF])
                self.assertEqual(rw.handle_ptt('s2', 'ptt-block', blk), b'\x06')
            self.assertEqual(mlink.ptt_blocks, 2)
            # Wrong block offset rejected
            bad = b'\x57' + (0).to_bytes(2, 'big') + bytes(1024)
            bad += bytes([(sum(bad) + 0x46) & 0xFF])
            with self.assertRaises(ValueError):
                rw.handle_ptt('s2', 'ptt-block', bad)
            rw.handle_ptt('s2', 'ptt-close', b'')


if __name__ == '__main__':
    unittest.main()

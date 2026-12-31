"""Exercise the HF loopback service without real serial devices or bundled firmware."""
import base64
from contextlib import nullcontext
import gzip
import hashlib
from http.client import HTTPConnection
import json
import os
from pathlib import Path
import struct
import threading
import unittest
from unittest.mock import patch
import zlib

from test_local import local

hf = local.hf_local
WORD = struct.Struct('<I')
INDEX = struct.Struct('<H')
DELTA_SECTORS = (*range(0x28000,0xc5000,4096),0x11000,0x185000)
CLOSED = b'\r\nOK HF BRIDGE CLOSED\r\n> '
EARLY_RX = bytes.fromhex('0d 0a 48 4b 4c 46 42 4f 4f 54 2e 2e 2e 2e 2e 2e 0d 0a 48 46 44 31 15 40 c8')


class FakeHF:
    def __init__(self, image=b''):
        self.data = bytearray(image)
        self.bank = bytearray([255])*hf.BANK_SIZE
        self.buf = bytearray()
        self.writes = []
        self.commands = []
        self.grant = True
        self.bad_ack = False
        self.trailer = []
        self.extra_ack = b''
        self.crc_prefix = hf.PREFIX
        self.version_line = b'OK FW=v0.4.0 HF=02000000\r\n> '

    def read_exact(self, n, deadline):
        if len(self.buf) < n:
            raise TimeoutError('mock UART empty')
        result = self.buf[:n]
        del self.buf[:n]
        return bytes(result)

    def read_available(self, timeout):
        if not self.buf and self.trailer:
            return self.trailer.pop(0)
        if not self.buf and self.extra_ack and self.commands[-1:] == [hf.CONNECT]:
            self.buf.extend(self.extra_ack)
            self.extra_ack = b''
        return self.read_exact(len(self.buf), None) if self.buf else b''

    def send(self, b, deadline):
        self.commands.append(b[:13])
        if b == b'\x15\r':
            self.buf.extend(b'\r\n> > ')
        elif b == b'version\r':
            self.buf.extend(self.version_line)
        elif b == b'hf stats\r':
            self.buf.extend(b'OK VER=01020032 RX=4 BAD=0 TIMEOUT=0 WRITE_ERR=0 DROP=0 LOST=0\r\n> ')
        elif b == b'hf bridge flash\r':
            self.buf.extend(b'WAIT HF MENU 2s 20s\r\n')
            if self.grant:
                self.buf.extend(b'OK HF BRIDGE FLASH 115200\r\n')
        elif b == hf.CONNECT:
            self.buf.extend(hf.ACK)
        elif b.startswith(hf.CHECK[:5]) and b != hf.CHECK:
            start,end = struct.unpack('<II',b[5:])
            assert start in hf.BANK_PAGES and end < hf.BANK+hf.BANK_SIZE
            assert end-start+1 in (hf.SECTOR,hf.BANK_SIZE)
            part = self.bank[start-hf.BANK:end-hf.BANK+1]
            self.buf.extend(self.crc_prefix + WORD.pack(zlib.crc32(part)^0xffffffff))
        elif b == hf.CHECK:
            crc = (zlib.crc32(self.data) ^ 0xffffffff) if self.data else hf.STOCK
            self.buf.extend(self.crc_prefix + WORD.pack(crc))
            if self.writes:
                self.trailer = [EARLY_RX, bytes(32768), CLOSED[:7], CLOSED[7:]]
        elif b == b'hf bridge rx\r':
            self.buf.extend(b'OK HF BRIDGE RX 115200\r\nHFD1')
        elif b.startswith(hf.EXT):
            erase = len(b) == 13
            a = b[9:] if erase else b[8:12]
            addr = WORD.unpack(a)[0]
            if addr < hf.BANK and not self.data:
                # Protocol-only tests have no factory fixture. Allocate on first write.
                self.data = bytearray(hf.SIZE)
            mem, base = (self.bank, hf.BANK) if addr >= hf.BANK else (self.data, hf.FIRST)
            offset = addr-base
            assert 0 <= offset <= len(mem)-hf.SECTOR and offset % hf.SECTOR == 0
            if erase:
                assert b[5:9] == b'\x06\x00\x0f\x20'
                mem[offset:offset+4096] = b'\xff'*4096
                self.buf.extend(hf.REPLY+b'\x07\x00\x0f\x00\x20'+(bytes(4) if self.bad_ack else a))
            else:
                assert b[5:8] == b'\x05\x10\x07' and len(b) == 4108
                mem[offset:offset+4096] = b[12:]
                self.buf.extend(hf.REPLY+b'\x06\x00\x07\x00'+a)
                self.writes.append(addr)
        else:
            raise AssertionError(b[:13])


class TestHF(unittest.TestCase):
    def setUp(self):
        self.cable = local.Cable('mock', False)
        self.port = FakeHF()
        mock = patch.object(local, 'open_serial', side_effect=lambda _: nullcontext(self.port))
        mock.start()
        self.addCleanup(mock.stop)
        self.addCleanup(self.cable.close)

    def call(self, action, data=b''):
        return self.cable.handle_hf('one', 'hf-'+action, data)

    def connect(self):
        for action in ('open', 'request', 'grant', 'identify'):
            self.call(action)

    def test_unknown_extension_and_invalid_mask(self):
        self.connect()
        with self.assertRaises(ValueError):
            self.call('bank',bytes(hf.BANK_SIZE))
        self.assertFalse(self.port.writes)
        self.port.bank[0]=1
        with self.assertRaisesRegex(ValueError,'unknown extension'):
            hf.Session(self.port).bank_check(bytes(hf.BANK_SIZE))
        self.assertFalse(self.port.writes)

    def test_readonly_versions(self):
        ro = local.Cable('mock', True)
        self.addCleanup(ro.close)
        with self.assertRaises(ValueError):
            ro.handle_hf('one', 'hf-versions', b'unexpected')
        self.assertEqual(ro.handle_hf('one', 'hf-versions', b''), self.port.version_line)
        self.assertEqual(self.port.commands, [b'\x15\r', b'version\r'])
        self.assertIsNone(ro.link)
        self.port.version_line = b'ERR unknown command or arguments; use help\r\n> '
        self.assertIn(b'OK VER=01020032', ro.handle_hf('one', 'hf-versions', b''))
        self.assertEqual(self.port.commands[2:], [b'\x15\r', b'version\r', b'hf stats\r'])
        self.assertIsNone(ro.link)
        self.call('open')
        with self.assertRaises(ValueError):
            self.call('versions')
        self.assertEqual(self.cable.mode, 'hf')

    def test_ownership(self):
        with self.assertRaises(ValueError):
            local.Cable('mock', True).handle_hf('one', 'hf-open', b'')
        self.call('open')
        with self.assertRaises(ValueError):
            self.cable.handle_hf('two', 'hf-close', b'')
        with self.assertRaises(ValueError):
            self.cable.handle_hf('one', 'hf-request', b'', 'other')
        self.assertEqual(self.cable.mode, 'hf')
        with self.assertRaises(ValueError):
            self.call('identify')
        self.assertFalse(self.port.commands)

    def test_early_reader_before_console(self):
        self.connect()
        self.port.trailer = [EARLY_RX, CLOSED, b'HFD1', bytes(16384), CLOSED[:1], CLOSED[1:]]
        self.call('finish')
        self.assertEqual(self.cable.hf.phase, 'done')
        self.assertFalse(self.port.trailer)
        self.assertEqual(self.port.commands[-1], hf.CHECK)

    def test_missing_console_stops_before_rx(self):
        self.connect()
        self.port.trailer = [EARLY_RX]
        with patch.object(hf.time, 'monotonic', side_effect=range(0,100,10)):
            with self.assertRaisesRegex(TimeoutError, 'bridge close'):
                self.call('finish')
        self.assertEqual(self.port.commands[-1], hf.CHECK)
        self.assertIsNone(self.cable.link)

    def test_resume_no_flash(self):
        self.call('open')
        self.call('resume')
        self.assertEqual(self.call('data'), b'HFD1')
        self.assertEqual(self.port.commands, [b'\x15\r', b'hf bridge rx\r'])
        with self.assertRaises(ValueError):
            self.call('sector', INDEX.pack(0))
        self.assertFalse(self.port.writes)

    def test_console_stale_fd(self):
        self.port.buf.extend(b'\xfd'*32)
        self.connect()
        self.assertEqual(self.port.commands[0], b'\x15\r')
        self.assertEqual(self.port.commands[-1], hf.CHECK)
        self.assertFalse(self.port.writes)

    def test_console_waits_for_stream_exit(self):
        self.port.trailer = [EARLY_RX, bytes(4096), CLOSED[:6], CLOSED[6:]]
        self.connect()
        self.assertFalse(self.port.trailer)
        self.assertEqual(self.port.commands[0], b'\x15\r')

    def test_stream_never_syncs(self):
        self.port.trailer = [EARLY_RX, bytes(4096)]*256
        with self.assertRaisesRegex(ValueError, 'active stream'):
            self.connect()
        self.assertEqual(self.port.commands, [])

    def test_pl2303_recovers_once_before_sync(self):
        first = FakeHF()
        first.trailer = [b'\xfd'*512]*10
        with patch.object(local, 'open_serial', side_effect=[nullcontext(first),nullcontext(self.port)]), \
                patch.object(local, 'mac_serial_paths', return_value=['mock']), \
                patch.object(local, 'reconnect_pl2303') as recover, \
                patch.object(hf.time, 'monotonic', side_effect=range(100)), \
                patch.object(hf.time, 'sleep'):
            self.call('open')
            self.call('request')
            recover.assert_called_once_with('mock', print)
            self.assertFalse(first.commands)
            self.assertEqual(self.port.commands, [b'\x15\r', b'hf bridge fla'])

    def test_noise_after_grant_never_reconnects(self):
        for action in ('open','request','grant'):
            self.call(action)
        self.port.buf.extend(b'\xfd'*256)
        with patch.object(local, 'reconnect_pl2303') as recover:
            with self.assertRaisesRegex(ValueError, 'unexpected RX'):
                self.call('identify')
            recover.assert_not_called()
        self.assertNotIn(hf.CONNECT, self.port.commands)

    def test_no_erase(self):
        self.port.grant = False
        with self.assertRaises(TimeoutError):
            self.connect()
        self.assertNotIn(hf.CONNECT, self.port.commands)
        self.port.grant = True
        self.connect()
        with self.assertRaisesRegex(ValueError, 'SHA-256'):
            self.call('target', bytes(hf.SIZE))
        self.connect()
        with self.assertRaises(ValueError):
            self.call('sector', INDEX.pack(0))
        self.assertFalse(any(b.startswith(hf.EXT) for b in self.port.commands))

    def test_delayed_connect_and_crc_diagnostics(self):
        self.port.extra_ack = hf.ACK
        self.connect()
        self.assertNotIn(b'hf stats\r', self.port.commands)
        self.call('close')
        self.port.extra_ack = b'\xff'
        with self.assertRaisesRegex(ValueError, 'after CONNECT.*ff'):
            self.connect()
        self.port.crc_prefix = bytes.fromhex('04 0e 05 01 e0 fc 01')
        with self.assertRaisesRegex(ValueError, 'preflight CRC.*04 0e 05.*expected 04 0e 08'):
            self.connect()
        self.assertFalse(any(b.startswith(hf.EXT) for b in self.port.commands))

    def test_full_application_and_index_guard(self):
        self.assertEqual(sorted(hf.UPDATE), list(range(0x11000,0x186000,4096)))
        self.assertEqual(hf.UPDATE[-2:], (0x11000,0x185000))
        self.assertEqual(len(hf.UPDATE), 373)
        self.assertEqual(len(DELTA_SECTORS), 159)
        for i, payload in ((0,bytes(1)), (256,INDEX.pack(0)), (256,bytes([0,0,1])),
                           (372,INDEX.pack(373)), (373,INDEX.pack(373))):
            self.connect()
            s = self.cable.hf
            s.phase, s.image, s.plan, s.index = 'writing', bytes(hf.SIZE), hf.UPDATE, i
            with self.assertRaisesRegex(ValueError, 'wrong sector sequence'):
                self.call('sector', payload)
        self.assertFalse(any(b.startswith(hf.EXT) for b in self.port.commands))

    def test_slow_erase_does_not_prevent_write(self):
        self.connect()
        s = self.cable.hf
        s.phase, s.image, s.plan, s.index = 'writing', bytes(hf.SIZE), hf.UPDATE, 0
        send = s.send
        def slow_erase(data):
            send(data)
            if len(data) == 13:
                s.start_by = 0
        s.send = slow_erase
        self.call('sector', INDEX.pack(0))
        self.assertEqual(self.port.writes, [hf.UPDATE[0]])

    def test_bad_ack_and_expiry(self):
        for fault in ('bad_ack', 'expired', 'order'):
            self.connect()
            s = self.cable.hf
            s.phase, s.image, s.plan, s.index = 'writing', bytes(hf.SIZE), hf.UPDATE, 0
            self.port.bad_ack = fault == 'bad_ack'
            if fault == 'expired':
                s.start_by = 0
            with self.assertRaises(ValueError):
                self.call('sector', INDEX.pack(int(fault == 'order')))
            self.assertFalse(self.port.writes)
            self.assertIsNone(self.cable.link)
        self.assertEqual(sum(b.startswith(hf.EXT) for b in self.port.commands), 1)

    @unittest.skipUnless(os.getenv('HF_STOCK'), 'set HF_STOCK to a private factory BIN')
    def test_http_update_backup_restore(self):
        stock = Path(os.environ['HF_STOCK']).read_bytes()
        self.assertEqual(hashlib.sha256(stock).hexdigest(), hf.HASHES[hf.STOCK])
        src = local.HF_PATCH.read_text()
        delta = json.loads(src[src.index('{'):src.rindex('}')+1])
        def patch_image(image, key, plan):
            mask = gzip.decompress(base64.b64decode(delta[key]))
            self.assertEqual(len(mask), len(plan)*4096)
            target = bytearray(image)
            for i, addr in enumerate(plan):
                off = addr-hf.FIRST
                target[off:off+4096] = bytes(a^b for a, b in zip(image[off:off+4096], mask[4096*i:]))
            return bytes(target)
        v2 = patch_image(stock, 'v2', DELTA_SECTORS)
        sync = patch_image(v2, 'sync', (0x36000, 0x51000, 0x56000, 0x5e000, 0x62000, 0xa1000, 0x185000))
        ysf_sectors = (0x2d000, 0x36000, 0x38000, 0x42000, 0x43000, 0x44000, 0x55000, 0x56000,
                                      0x57000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000)
        ysf = patch_image(sync, 'ysf', ysf_sectors)
        dn = patch_image(sync, 'dn', ysf_sectors)
        drive = patch_image(dn, 'drive', (0x2d000, 0x36000, 0x38000, 0x42000, 0x43000, 0x44000, 0x4d000, 0x4e000, 0x4f000,
                                          0x56000, 0x57000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000))
        reduced = patch_image(drive, 'reduced', (0x2d000, 0x36000, 0x38000, 0x42000, 0x43000, 0x56000, 0x57000,
                                                 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000))
        reader_reduced = patch_image(reduced, 'readerReduced', hf.ENDPOINTS)
        reader_drive = patch_image(drive, 'readerDrive', hf.ENDPOINTS)
        reader_dn = patch_image(dn, 'readerDn', hf.ENDPOINTS)
        reader_ysf = patch_image(ysf, 'readerYsf', hf.ENDPOINTS)
        reader_sync = patch_image(sync, 'readerSync', hf.ENDPOINTS)
        reader = patch_image(stock, 'reader', hf.ENDPOINTS)
        reader2 = patch_image(v2, 'reader2', hf.ENDPOINTS)
        pairs = ((stock, reader), (v2, reader2), (sync, reader_sync), (ysf, reader_ysf),
                 (dn, reader_dn), (drive, reader_drive), (reduced, reader_reduced))
        extra = {}
        for key, plan in {
            'audio': (0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x42000, 0x43000, 0x44000, 0x48000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000),
            'multi': (0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x42000, 0x43000, 0x44000, 0x48000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000),
            'digital': (0x2d000, 0x33000, 0x34000, 0x36000, 0x38000, 0x40000, 0x42000, 0x43000, 0x44000, 0x48000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x185000),
            'conventional': (0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x41000, 0x42000, 0x43000, 0x44000, 0x48000, 0x49000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x59000, 0x5b000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x79000, 0x7b000, 0x7c000, 0x7d000, 0x185000),
            'dstar': (0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x41000, 0x42000, 0x43000, 0x44000, 0x48000, 0x49000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5b000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x79000, 0x7b000, 0x7c000, 0x7d000, 0x185000),
            'm17': (0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x41000, 0x42000, 0x43000, 0x44000, 0x48000, 0x49000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5b000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x79000, 0x7b000, 0x7c000, 0x7d000, 0x185000),
        }.items():
            app = patch_image(sync, key, plan)
            temp = patch_image(app, 'reader'+key.title(), hf.ENDPOINTS)
            extra[key] = app
            pairs += ((app, temp),)
        for parent, temp in pairs:
            for source, dest in ((parent,temp),(temp,parent)):
                state = bytearray(source)
                for addr in hf.ENDPOINTS:
                    off = addr-hf.FIRST
                    for data in (b'\xff'*4096, dest[off:off+4096]):
                        state[off:off+4096] = data
                        if state != parent:
                            before = zlib.crc32(state)^0xffffffff
                            after = zlib.crc32(parent)^0xffffffff
                            self.assertIn(before, hf.UPDATE_SOURCES)
                            self.assertTrue(all(state[i:i+4096] == reduced[i:i+4096] for i in range(0,hf.SIZE,4096)
                                                if i+hf.FIRST not in DELTA_SECTORS))
                            self.assertEqual(hf.PLANS[before,after], tuple(a for a in hf.ENDPOINTS
                                if state[a-hf.FIRST:a-hf.FIRST+4096] != parent[a-hf.FIRST:a-hf.FIRST+4096]))
        self.port.data = bytearray(stock)
        with local.create('mock', False) as server:
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            def post(action, payload=b''):
                conn = HTTPConnection(server.host, timeout=3)
                conn.request('POST', server.prefix+'hf-'+action, payload, {
                    'Origin':'http://'+server.host, 'X-CPS-Session':'a'*36, 'X-CPS-Port':'mock'})
                response = conn.getresponse()
                data = response.read()
                conn.close()
                self.assertEqual(response.status, 200, data[:80])
                return data
            try:
                mask = gzip.decompress(base64.b64decode(delta['bank']))
                bank = bytes(a ^ b for a,b in zip(stock,mask))
                self.assertEqual(hashlib.sha256(bank).hexdigest(),hf.BANK_SHA)
                self.port.data = bytearray(stock)
                self.port.bank[:4096] = bank[:4096]  # resume an interrupted stage
                for action in ('open','request','grant','identify'):
                    post(action)
                self.assertEqual(post('bank',bank),bytes(range(1,8)))
                for i in range(7):
                    post('sector',INDEX.pack(i))
                self.assertEqual(self.port.writes,list(hf.BANK_PAGES[1:]))
                self.assertEqual(post('verify'),WORD.pack(hf.STOCK))
                post('finish')
                post('close')
                self.assertEqual(self.port.bank,bank)
                self.assertEqual(self.port.data,stock)
                # Each version supports a two-sector reader install/restore
                # and full upgrade from either the application or its reader.
                cases = [(src, dst, full) for app, temp in pairs
                         for src, dst, full in ((app, temp, False), (temp, app, False),
                                               (app, reduced, True), (temp, reduced, True))]
                cases.extend((reduced, extra[k], True) for k in ('conventional','dstar','m17','multi'))
                for source, image, upgrade in cases:
                    self.port.data = bytearray(source)
                    self.port.buf.extend(b'\xfd'*32)
                    self.port.writes.clear()
                    for action in ('open', 'request', 'grant', 'identify'):
                        post(action)
                    if image == extra['multi'] and upgrade:
                        self.assertEqual(post('bank',bank),b'')
                    post('update-full' if upgrade else 'target', image)
                    count = 373 if upgrade else 2
                    for i in range(count):
                        post('sector', INDEX.pack(i))
                    self.assertEqual(tuple(self.port.writes), hf.UPDATE if upgrade else hf.ENDPOINTS)
                    post('verify')
                    post('finish')
                    self.assertEqual(self.port.data, image)
                    if any(image == temp for _, temp in pairs):
                        post('rx')
                        self.assertEqual(post('data'), b'HFD1')
                    post('close')
            finally:
                server.shutdown()
                thread.join()

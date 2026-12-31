"""Optional loopback transport for the static CPS page. No third-party packages."""
import argparse
import json
from urllib.parse import unquote
import secrets
import struct
import sys
import threading
import time
import webbrowser
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import hf_local

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT.parent / 'firmware' / 'tools'))
from cps_check import HELLO, VERSION, EXIT, checked, exchange, open_serial
from flash import (ACK, BLOCK_COUNT, BLOCK_SIZE, ERASE_APP, InitialHandshakeFailure,
                   exchange as ptt_exchange, handshake as ptt_handshake,
                   mac_serial_paths, reconnect_pl2303)

DUMPER_HEADER = struct.Struct('<4sIHBB')
DUMPER_WORD = struct.Struct('<I')

# A source checkout can have symlinks disabled. Releases are self-contained.
HF_PATCH = ROOT.parent / 'hf685x/patches/hf-delta.js'
if not HF_PATCH.is_file():
    HF_PATCH = ROOT / 'hf-delta.js'

ASSETS = {'index.html': 'text/html', 'style.css': 'text/css', 'i18n.js': 'text/javascript',
          'directory.js': 'text/javascript', 'editing.js': 'text/javascript', 'bulk.js': 'text/javascript', 'workspace.js': 'text/javascript', 'app.js': 'text/javascript', 'serial.js': 'text/javascript',
          'hf.js': 'text/javascript', 'hf-delta.js': 'text/javascript', 'hf-wizard.js': 'text/javascript',
          'maintenance.js': 'text/javascript', 'local.js': 'text/javascript',
          'codeplug.js': 'text/javascript', 'release-bundle.js': 'text/javascript'}


def serial_ports():
    # macOS exposes cu and tty aliases for each device. Use only the callout.
    patterns = ('cu.*',) if sys.platform == 'darwin' else (
        'ttyUSB*', 'ttyACM*', 'ttyAMA*', 'ttyS[0-9]*', 'rfcomm*', 'cuaU*')
    return sorted(str(path) for pattern in patterns for path in Path('/dev').glob(pattern)
                  if not path.is_symlink() and path.is_char_device()
                  and path.name not in ('cu.Bluetooth-Incoming-Port', 'cu.debug-console'))


class Cable:
    def __init__(self, port, readonly):
        self.fixed = port
        self.port = port
        self.readonly = readonly
        self.stream = None
        self.link = None
        self.owner = None
        self.mode = None  # 'cps' | 'dumper' | 'ptt' | 'hf'
        self.hf = None
        self.last = 0
        self.ptt_erased = False
        self.ptt_next = 0

    def close(self):
        try:
            if self.link and self.mode == 'cps':
                self.link.send(EXIT, time.monotonic()+1)
                time.sleep(.05)
        finally:
            self.link = self.owner = self.mode = self.hf = None
            self.ptt_erased = False
            self.ptt_next = 0
            if self.stream:
                stream, self.stream = self.stream, None
                stream.__exit__(None, None, None)

    def _require_port(self, port):
        port = port or self.fixed
        if not port or port not in self.ports():
            raise ValueError('串口不可用，请刷新并重新选择')
        return port

    def connect(self, owner):
        for attempt in range(2):
            stream = open_serial(self.port)
            link = stream.__enter__()
            try:
                if link.read_available(.15):
                    raise ValueError('握手前有异常数据，请检查电台菜单')
                if exchange(link, HELLO, 1) != b'\x06':
                    raise ValueError('握手未获确认')
            except (OSError, ValueError):
                stream.__exit__(None, None, None)
                if attempt or not mac_serial_paths(self.port):
                    raise
                print('握手前连接异常，重连编程线一次', flush=True)
                reconnect_pl2303(self.port, print)
                time.sleep(.5)
                continue
            self.stream, self.link, self.owner, self.mode = stream, link, owner, 'cps'
            self.negotiated = self.writable = False
            self.read = set()
            self.next_block = None
            self.armed = False
            return b'\x06'

    def ports(self):
        return [self.fixed] if self.fixed else serial_ports()

    def handle(self, owner, frame, port=None):
        if self.mode and self.mode != 'cps':
            raise ValueError('当前正在执行备份或刷写任务，请等待完成')
        if self.owner and owner != self.owner:
            raise ValueError('另一页面正在使用编程线，请先断开')
        port = port or self.fixed
        if self.link and port != self.port:
            raise ValueError('请断开连接后再切换串口')
        if frame == HELLO and not self.link:
            self.port = self._require_port(port)
        self.last = time.monotonic()
        try:
            if frame == EXIT:
                self.close()
                return b''
            if frame == HELLO and not self.link:
                return self.connect(owner)
            if not self.link or len(frame) < 4 or sum(frame[:-1]) % 256 != frame[-1]:
                raise ValueError('连接已断开或请求校验失败')
            if frame == VERSION and not self.negotiated:
                info = exchange(self.link, frame, 7)
                checked(info, b'UV4R')
                if info[4] not in (1, 2, 3):
                    raise ValueError('不支持此写频版本')
                self.blocks = set(range(8,12)) | set(range(16,64))
                self.limits = {0x90:4, 0x91:48}
                if info[4] >= 2:
                    self.blocks.update(range(376,584), range(792,812))
                    self.limits.update({0x94:208, 0x95:20})
                if info[4] >= 3:
                    self.blocks.update(range(120,248))
                    self.limits[0x93] = 128
                self.negotiated = True
                self.writable = not self.readonly and info[5] == 1
                info[5] = int(self.writable)
                info[6] = sum(info[:6]) % 256
                return info
            if not self.negotiated:
                raise ValueError('未确认电台版本')
            cmd, high, block = frame[:3]
            if cmd == 0x52 and len(frame) == 4 and high*256+block in self.blocks:
                block += high*256
                data = exchange(self.link, frame, 1028)
                checked(data, frame[:3])
                self.read.add(block)
                return data
            if not self.writable or self.read != self.blocks:
                raise ValueError('只读模式或尚未完成读取')
            if len(frame) == 5 and cmd == 0x34 and frame[3] == 0x12 and not self.armed:
                ack = exchange(self.link, frame, 1)
                self.armed = ack == b'\x06'
                return ack
            if self.armed and len(frame) == 1028 and high == 0 and block < self.limits.get(cmd, 0):
                if (self.next_block is None and block % 4) or (
                        self.next_block is not None and (cmd, block) != self.next_block):
                    raise ValueError('扇区块顺序错误')
                for i in (0, 512):
                    self.link.send(frame[i:i+512], time.monotonic()+1)
                    time.sleep(.055)
                self.link.send(frame[1024:], time.monotonic()+1)
                ack = self.link.read_exact(1, time.monotonic()+4)
                if ack != b'\x06':
                    raise ValueError('写入未确认，已停止')
                self.armed = block % 4 != 3
                self.next_block = (cmd, block+1) if self.armed else None
                return ack
            raise ValueError('不支持的请求')
        except Exception:
            self.close()
            raise

    def handle_dumper(self, owner, action, payload, port=None):
        if self.owner and owner != self.owner:
            raise ValueError('串口正被另一会话占用，请先断开')
        if self.mode and self.mode != 'dumper':
            raise ValueError('请先断开当前写频或刷写连接')
        self.last = time.monotonic()
        try:
            if action == 'dumper-close':
                self.close()
                return b''
            if action == 'dumper-open':
                if self.link:
                    raise ValueError('Dumper 连接已打开')
                self.port = self._require_port(port)
                stream = open_serial(self.port)
                link = stream.__enter__()
                self.stream, self.link, self.owner, self.mode = stream, link, owner, 'dumper'
                return b''
            if action == 'dumper-req':
                if not self.link or self.mode != 'dumper':
                    raise ValueError('Dumper 串口未连接')
                if len(payload) != 16:
                    raise ValueError('Dumper 请求帧长度错误')
                magic, offset, size, region, status = DUMPER_HEADER.unpack_from(payload, 0)
                if magic != b'DMU1' or status != 0 or region > 4 or size > BLOCK_SIZE:
                    raise ValueError('不支持的 Dumper 请求')
                if zlib.crc32(payload[:12]) != DUMPER_WORD.unpack_from(payload, 12)[0]:
                    raise ValueError('Dumper 请求 CRC-32 错误')
                try:
                    return self.link.request(region, offset, size)
                except (TimeoutError, OSError, ValueError):
                    if region != 0 or not mac_serial_paths(self.port):
                        raise
                    stream, self.stream = self.stream, None
                    self.link = None
                    if stream:
                        stream.__exit__(None, None, None)
                    print('Dumper 握手超时，重连编程线一次', flush=True)
                    reconnect_pl2303(self.port, print)
                    time.sleep(.5)
                    stream = open_serial(self.port)
                    link = stream.__enter__()
                    self.stream, self.link = stream, link
                    return self.link.request(region, offset, size)
            raise ValueError('不支持的 Dumper 操作')
        except Exception:
            self.close()
            raise

    def _open_hf(self, owner):
        stream = open_serial(self.port)
        link = stream.__enter__()
        self.stream, self.link, self.owner, self.mode = stream, link, owner, 'hf'
        self.hf = hf_local.Session(link)

    def handle_hf(self, owner, action, payload, port=None):
        query = action == 'hf-versions'
        if query and (self.mode or payload):
            raise ValueError('请先断开当前连接 / disconnect first')
        if self.readonly and not query:
            raise ValueError('只读模式禁止基带擦写 / HF operations require write access')
        if self.mode and (self.mode != 'hf' or owner != self.owner or (port or self.fixed) != self.port):
            raise ValueError('串口会话冲突 / serial session conflict')
        self.last = time.monotonic()
        try:
            if action == 'hf-close' and not payload:
                self.close()
                return b''
            if query or (action == 'hf-open' and not payload and not self.link):
                self.port = self._require_port(port)
                self._open_hf(owner)
                if not query:
                    return b''
            if self.hf is None:
                raise ValueError('基带串口未连接 / HF serial session closed')
            try:
                return self.hf.handle(action, payload)
            except hf_local.StuckInput:
                # Only a pre-sync idle fault can re-enumerate a PL2303.
                # Never replay a request once any command has been sent.
                if self.hf.phase != 'console' or not mac_serial_paths(self.port):
                    raise
                self.close()
                reconnect_pl2303(self.port, print)
                time.sleep(.5)
                self._open_hf(owner)
                return self.hf.handle(action, payload)
        except Exception:
            self.close()
            raise
        finally:
            if query and self.hf:
                self.close()

    def handle_ptt(self, owner, action, payload, port=None):
        if self.readonly:
            raise ValueError('当前为 --read-only 只读模式，禁止刷写固件')
        if self.owner and owner != self.owner:
            raise ValueError('串口正被另一会话占用，请先断开')
        if self.mode and self.mode != 'ptt':
            raise ValueError('请先断开当前写频或备份连接')
        self.last = time.monotonic()
        try:
            if action == 'ptt-close':
                self.close()
                return b''
            if action == 'ptt-open':
                if self.link:
                    raise ValueError('PTT 刷写会话已打开')
                self.port = self._require_port(port)
                recover = bool(mac_serial_paths(self.port))
                for attempt in range(3 if recover else 2):
                    if attempt == 2:
                        reconnect_pl2303(self.port, print)
                        time.sleep(.5)
                    stream = open_serial(self.port)
                    link = stream.__enter__()
                    try:
                        ptt_handshake(link, report=lambda *_: None)
                    except InitialHandshakeFailure:
                        stream.__exit__(None, None, None)
                        if attempt == 0:
                            time.sleep(.5)
                            continue
                        if attempt == 1 and recover:
                            continue
                        raise
                    except Exception:
                        stream.__exit__(None, None, None)
                        raise
                    self.stream, self.link, self.owner, self.mode = stream, link, owner, 'ptt'
                    self.ptt_erased = False
                    self.ptt_next = 0
                    return ACK
            if not self.link or self.mode != 'ptt':
                raise ValueError('PTT 刷写会话未连接')
            if action == 'ptt-erase':
                if self.ptt_erased:
                    raise ValueError('应用区已擦除，请勿重复擦除')
                ptt_exchange(self.link, ERASE_APP, 'Application erase', 45)
                self.ptt_erased = True
                self.ptt_next = 0
                return ACK
            if action == 'ptt-block':
                if not self.ptt_erased or self.ptt_next >= BLOCK_COUNT:
                    raise ValueError('请先擦除应用区，或块序已越界')
                if len(payload) != BLOCK_SIZE + 4 or payload[0] != 0x57:
                    raise ValueError('应用写块帧格式错误')
                expected_offset = (self.ptt_next * BLOCK_SIZE) & 0xFFFF
                if int.from_bytes(payload[1:3], 'big') != expected_offset:
                    raise ValueError('应用写块序号不连续')
                if ((sum(payload[:-1]) + 0x46) & 0xFF) != payload[-1]:
                    raise ValueError('应用写块校验和错误')
                ptt_exchange(self.link, payload, f'Application block {self.ptt_next + 1}/{BLOCK_COUNT}', 4)
                self.ptt_next += 1
                return ACK
            raise ValueError('不支持的 PTT 操作')
        except Exception:
            self.close()
            raise


class Handler(BaseHTTPRequestHandler):
    def handle(self):
        try:
            super().handle()
        except (BrokenPipeError, ConnectionResetError):
            # A browser may abandon a speculative request or close a tab.
            pass

    def log_message(self, *args):
        pass  # Do not log access keys or radio data.

    def respond(self, code, body, mime='text/plain'):
        self.send_response(code)
        self.send_header('Content-Type', mime)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Referrer-Policy', 'no-referrer')
        self.send_header('X-Frame-Options', 'DENY')
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.end_headers()
        self.wfile.write(body)

    def valid(self):
        return self.headers.get('Host') == self.server.host and self.path.startswith(self.server.prefix)

    def do_GET(self):
        if self.path == '/favicon.ico':
            return self.respond(204, b'')
        asset = self.path[len(self.server.prefix):] or 'index.html'
        if self.valid() and asset == 'ports':
            cable = self.server.cable
            body = json.dumps(dict(ports=cable.ports(), fixed=cable.fixed, readonly=cable.readonly)).encode()
            return self.respond(200, body, 'application/json')
        source = HF_PATCH if asset == 'hf-delta.js' else ROOT / asset
        if not self.valid() or asset not in ASSETS or not source.is_file():
            return self.send_error(404)
        body = source.read_bytes()
        if asset == 'index.html':
            body = body.replace(b"connect-src 'none'", b"connect-src 'self'")
            inject = b'<script src="local.js"></script>'
            if (ROOT / 'release-bundle.js').is_file() and b'release-bundle.js' not in body:
                inject = b'<script src="release-bundle.js"></script>' + inject
            body = body.replace(b'<script src="app.js">', inject + b'<script src="app.js">')
        self.respond(200, body, ASSETS[asset]+'; charset=utf-8')

    def do_POST(self):
        owner = self.headers.get('X-CPS-Session', '')
        action = self.path[len(self.server.prefix):] if self.valid() else ''
        allowed = ('frame', 'dumper-open', 'dumper-req', 'dumper-close',
                   'ptt-open', 'ptt-erase', 'ptt-block', 'ptt-close') + hf_local.ACTIONS
        if (not self.valid() or action not in allowed or
                self.headers.get('Origin') != 'http://'+self.server.host or len(owner) != 36):
            return self.send_error(403)
        size = self.headers.get('Content-Length', '')
        max_size = hf_local.BANK_SIZE if action == 'hf-bank' else hf_local.SIZE if action in ('hf-target','hf-update-full') else 1028
        min_size = 4 if action == 'frame' else 0
        if not size.isdigit() or not min_size <= int(size) <= max_size:
            return self.send_error(400)
        self.connection.settimeout(50 if action in ('ptt-open', 'ptt-erase', 'hf-request', 'hf-resume', 'hf-versions') else 30 if action in ('dumper-req', 'hf-grant', 'hf-identify', 'hf-finish') else 10)
        data = self.rfile.read(int(size))
        if len(data) != int(size):
            return self.send_error(400)
        try:
            with self.server.lock:
                port = unquote(self.headers.get('X-CPS-Port', ''))
                if action == 'frame':
                    result = self.server.cable.handle(owner, data, port)
                elif action in hf_local.ACTIONS:
                    result = self.server.cable.handle_hf(owner, action, data, port)
                elif action.startswith('dumper-'):
                    result = self.server.cable.handle_dumper(owner, action, data, port)
                else:
                    result = self.server.cable.handle_ptt(owner, action, data, port)
        except (OSError, ValueError, RuntimeError) as exc:
            return self.respond(409, str(exc).encode(), 'text/plain; charset=utf-8')
        self.respond(200, result, 'application/octet-stream')


def create(port, readonly):
    server = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
    server.host = '127.0.0.1:'+str(server.server_port)
    server.prefix = '/'+secrets.token_urlsafe(24)+'/'
    server.cable = Cable(port, readonly)
    server.lock = threading.Lock()
    return server


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--port', help='restrict this session to a specific serial device')
    cli.add_argument('--read-only', action='store_true')
    cli.add_argument('--no-browser', action='store_true')
    cli.add_argument('--connect', action='store_true', help='read the radio when the local page opens')
    args = cli.parse_args()
    if args.connect and not args.port:
        cli.error('--connect requires --port')
    with create(args.port, args.read_only) as server:
        url = 'http://'+server.host+server.prefix+('#connect' if args.connect else '')
        print(url, flush=True)
        if not args.no_browser:
            webbrowser.open(url)
        try:
            server.timeout = 1
            while True:
                server.handle_request()
                with server.lock:
                    if server.cable.link and time.monotonic()-server.cable.last > 900:
                        server.cable.close()
        except KeyboardInterrupt:
            pass
        finally:
            with server.lock:
                server.cable.close()


if __name__ == '__main__':
    main()

"""Fixed HF6853 operations for the CPS loopback service. No arbitrary serial writes."""
import hashlib
import struct
import time
import zlib

FIRST, LAST, SECTOR = 0x11000, 0x185000, 4096
SIZE = LAST + SECTOR - FIRST
ENDPOINTS = (LAST, FIRST)
# All 373 application sectors, with reset entry and RBL metadata last.
UPDATE = (*range(FIRST + SECTOR, LAST, SECTOR), FIRST, LAST)
STOCK, V2, READER, READER2 = 0x0294a822, 0x30f52eb6, 0x5624a14a, 0xd368a3e4
SYNC, READER_SYNC = 0x2b41a16d, 0xea3859da
YSF, READER_YSF = 0x8bdc9bb2, 0x5a4faca0
DN, READER_DN = 0xdaf5ab4b, 0x9912ae95
DRIVE, READER_DRIVE = 0x67780608, 0x47d6b0fd
REDUCED, READER_REDUCED = 0x5838d486, 0xc49b8a38
HASHES = {
    REDUCED: '591502249a51e292eff8985dc74133b5f17c937244bc26662d1f402acdf36e8d',
    READER_REDUCED: '996ba3543f4b49fa5ecdffd8b0d40558aad02f8ec10be62542614da88197801b',
    DRIVE: '9a7f05493225fb4b2671fd9c801b90caf16b7c1b32babcdfdb15a3ea732766b4',
    READER_DRIVE: 'a0496ae12c84f4878c368fe47ca4f509f16011cd827a10a5a438118653177aa2',
    DN: '77afa0b40b669b9010230cf146b2062904988ba3d2ee157f78120df459108939',
    READER_DN: 'b91d145a1f4ae180142d248a9837cbb47b1df340932a6f3ca70286827952bdf7',
    YSF: '06c95d218a68499bc7f98825f8632fe27b29137360fcbc27c9e29a48530ea916',
    READER_YSF: '441e8637405bd6abda372e2978a3931382f24c5646292bd13730d2b473063cf3',
    SYNC: 'a5f3616fb08fd7a640c6b36a2d163014c751539ca66624325f12496921593f1e',
    READER_SYNC: '1f6acca8fecc6527a72af428b0018c25aeee45c6ebc353623cfd05b722a9ecfc',
    STOCK: 'f8f84eaf8779fad28914204d75732bb48390aec57679a91f61129420d75d7c01',
    V2: '1f1b9a4276d89e4fef40e0227bd733e1a6ea559a4fc6a4bc5591a4d686256072',
    READER: '4d2166e569187bbdc41dd3f35fa34101abe8fb1190bd18c10ad6da157ed0bfee',
    READER2: '9c0b36e1d62c6cc1606214df235aaa5b72da9a872f1e171ac24e8719c2710faa',
}
PLANS = {(REDUCED, READER_REDUCED): ENDPOINTS, (READER_REDUCED, REDUCED): ENDPOINTS,
         (DRIVE, READER_DRIVE): ENDPOINTS, (READER_DRIVE, DRIVE): ENDPOINTS,
         (DN, READER_DN): ENDPOINTS, (READER_DN, DN): ENDPOINTS,
         (YSF, READER_YSF): ENDPOINTS, (READER_YSF, YSF): ENDPOINTS,
         (SYNC, READER_SYNC): ENDPOINTS, (READER_SYNC, SYNC): ENDPOINTS,
         (STOCK, READER): ENDPOINTS, (V2, READER2): ENDPOINTS,
         (READER, STOCK): ENDPOINTS, (READER2, V2): ENDPOINTS}
# Upgrade rewrites both reader sectors as part of UPDATE. Keep this separate
# from removal: READER_REDUCED -> REDUCED can mean a 2-sector restore or a 373-sector update.
UPDATE_SOURCES = set(HASHES)
# Exact CRC states at completed reader erase/write boundaries.
for parent, states in [(STOCK, (0x59c1ea4b, 0xb84f45f8, 0xcbaad792, 0xb7aa0ef9, 0xecff4c90, 0x71713a48)),
                       (REDUCED, (0x40b1af4a, 0xfb4c03a3, 0x319a21a1, 0x7f6626d1, 0x67ef5d1d, 0x92eef684)),
                       (DRIVE, (0x3c3e28f9, 0x78013966, 0xb2d71b64, 0x03e9a162, 0x58af8f93, 0xadae240a)),
                       (DN, (0xdcc2f28e, 0xa6c5270e, 0x6c13050c, 0xe3157b15, 0xe52222d0, 0x10238949)),
                       (YSF, (0x797e735c, 0x6598253b, 0xaf4e0739, 0x46a9fac7, 0xb40b1229, 0x410ab9b0)),
                       (SYNC, (0xbfccab80, 0xd5efd041, 0x1f39f243, 0x801b221b, 0x149628f6, 0xe197836f)),
                       (V2, (0xc11ff04f, 0xecbf2a7f, 0x2669087d, 0xfec879d4, 0x0f22a72d, 0xfa230cb4))]:
    for state, addresses in zip(states, ((LAST,), (LAST,), ENDPOINTS, ENDPOINTS, (FIRST,), (FIRST,))):
        PLANS[state, parent] = addresses
        UPDATE_SOURCES.add(state)

CONNECT = bytes.fromhex('01 e0 fc 01 00')
ACK = bytes.fromhex('04 0e 05 01 e0 fc 01 00')
CHECK = bytes.fromhex('01 e0 fc 09 10 00 10 01 00 ff 5f 18 00')
PREFIX = bytes.fromhex('04 0e 08 01 e0 fc 10')
EXT = bytes.fromhex('01 e0 fc ff f4')
REPLY = bytes.fromhex('04 0e ff 01 e0 fc f4')
CLOSED = b'\r\nOK HF BRIDGE CLOSED\r\n> '
ACTIONS = ('hf-versions', 'hf-open', 'hf-resume', 'hf-request', 'hf-grant', 'hf-identify', 'hf-update-full', 'hf-target', 'hf-sector',
           'hf-verify', 'hf-finish', 'hf-rx', 'hf-data', 'hf-close')


def require(ok, message):
    if not ok:
        raise ValueError('HF6853 · ' + message)


class StuckInput(ValueError):
    """A uniform idle stream detected before the first host byte."""


class Session:
    def __init__(self, link):
        self.link = link
        self.phase = "console"
        self.target_crc = None

    def send(self, data):
        self.link.send(data, time.monotonic()+4)

    def expect(self, data, stage, seconds=4):
        try:
            reply = self.link.read_exact(len(data), time.monotonic()+seconds)
        except TimeoutError as exc:
            raise TimeoutError(f'HF6853 · {stage} · 等待应答超时 / timeout') from exc
        if reply != data:
            detail = reply.decode('ascii').strip() if reply.startswith(b'ERR ') and reply.isascii() else reply.hex(' ')
            raise ValueError(f'HF6853 · {stage} · RX {detail} · 预期 / expected {data.hex(" ")}')

    def prompt(self, seconds=3):
        reply = bytearray()
        deadline = time.monotonic()+seconds
        while len(reply) < 256:
            reply += self.link.read_exact(1, deadline)
            if reply.endswith(b'> '):
                return bytes(reply)
        raise ValueError('HF6853 · invalid console prompt')

    def quiet(self):
        extra = self.link.read_available(.03)
        require(not extra, f'{self.phase} · 串口有多余数据 / unexpected RX {extra[:32].hex(" ")}')

    def drain_console(self):
        # Only at initial attach. Do not discard any byte during a transaction.
        start = time.monotonic()
        total, uniform, tail = 0, True, b''
        while time.monotonic()-start < 18 and total < 512*1024:
            data = self.link.read_available(.2)
            if not data:
                return
            if not total:
                first = data[0]
            total += len(data)
            tail = data[-16:]
            uniform = uniform and data.count(first) == len(data)
            if uniform and total >= 128 and time.monotonic()-start >= 1:
                raise StuckInput(f'HF6853 · 串口持续重复 / stuck RX {first:02x} × {total} · '
                                 '请先退出透传并检查编程线 / exit bridge and check cable')
        raise ValueError('HF6853 · 串口持续输出，若仍在透传页请长按返回键 2 秒 / '
                         f'active stream, hold BACK in bridge · RX {tail.hex(" ")}')

    def sync(self):
        self.drain_console()
        self.send(b'\x15\r')
        reply = self.prompt()
        if reply == b'\r\n> ':
            self.expect(b'> ', '控制台同步 / console sync')
        else:
            require(reply == b'ERR invalid or overlong input\r\n> ', '请进入串口调试 / open Serial console')

    def versions(self):
        self.sync()
        self.send(b'version\r')
        reply = self.prompt(7)
        if reply == b'ERR unknown command or arguments; use help\r\n> ':
            # Legacy controller. Only its cached HF version is available.
            self.send(b'hf stats\r')
            return self.prompt()
        require(reply.startswith(b'OK FW='), '版本查询失败 / version query failed')
        return reply

    def request(self):
        self.sync()
        self.send(b'hf bridge flash\r')
        self.expect(b'WAIT HF MENU 2s 20s\r\n', '透传请求 / MENU request')
        self.phase = 'menu'
        return b''

    def identify(self):
        require(time.monotonic() < self.expires, '确认已过期 / grant expired')
        self.quiet()
        data = bytearray()
        # Match the MCU probe's 4 ms cadence through the early boot window.
        for _ in range(192):
            self.send(CONNECT)
            end = time.monotonic()+.004
            while (left := end-time.monotonic()) > 0:
                chunk = self.link.read_available(left)
                if not chunk:
                    break
                data.extend(chunk)
                if data.endswith(ACK):
                    self.settle_connect()
                    return self.crc()
        raise TimeoutError('HF6853 · 握手超时 / handshake timeout · RX '+(data[-32:].hex(' ') or '∅'))

    def settle_connect(self):
        # More than one CONNECT may be in flight. Only exact repeated ACKs are valid.
        tail = bytearray()
        while len(tail) <= 8*len(ACK):
            more = self.link.read_available(.04)
            if not more:
                break
            tail.extend(more)
        require(len(tail) <= 8*len(ACK) and tail == ACK * (len(tail)//len(ACK)),
                '握手后有异常数据 / after CONNECT · RX '+tail[:32].hex(' '))

    def crc(self):
        self.send(CHECK)
        stage = '写后 CRC / final CRC' if self.phase == 'writing' else '擦写前 CRC / preflight CRC'
        self.expect(PREFIX, stage, 12)
        try:
            return struct.unpack('<I', self.link.read_exact(4, time.monotonic()+3))[0]
        except TimeoutError as exc:
            raise TimeoutError(f'HF6853 · {stage} · CRC 数据不完整 / truncated CRC') from exc

    def target(self, data, update):
        self.target_crc = zlib.crc32(data) ^ 0xffffffff
        require(len(data) == SIZE and hashlib.sha256(data).hexdigest() == HASHES.get(self.target_crc),
                '固件校验失败 / target SHA-256 mismatch')
        if update:
            require(self.target_crc == REDUCED and self.current in UPDATE_SOURCES,
                    '禁止对该镜像升级 / unsupported update pair')
            self.plan = UPDATE
        else:
            self.plan = PLANS.get((self.current, self.target_crc))
        require(self.plan, '设备应用区 CRC 不符 / incompatible device CRC')
        self.image = data
        self.index = 0
        self.phase = 'writing'

    def sector(self, index):
        require(self.index < len(self.plan) and index == struct.pack('<H', self.index), '扇区乱序 / wrong sector sequence')
        addr = self.plan[self.index]
        require(FIRST <= addr <= LAST and not addr % SECTOR, 'invalid sector')
        address = struct.pack('<I', addr)
        payload = self.image[addr-FIRST:addr-FIRST+SECTOR]
        require(len(payload) == SECTOR, 'short sector')
        self.quiet()
        if self.index == 0:
            require(time.monotonic() < self.start_by, '预检已过期 / preflight expired')
        self.send(EXT+b'\x06\x00\x0f\x20'+address)
        self.expect(REPLY+b'\x07\x00\x0f\x00\x20'+address, f'擦除 / erase {addr:#08x}', 10)
        self.quiet()
        # Once an erase is acknowledged, the preflight deadline no longer applies.
        self.send(EXT+b'\x05\x10\x07'+address+payload)
        self.expect(REPLY+b'\x06\x00\x07\x00'+address, f'写入 / write {addr:#08x}', 10)
        self.index += 1

    def finish(self):
        # A verified application can start streaming before the MCU's idle
        # timer disconnects the loader. Discard this incomplete first pass.
        # Require the entire console trailer and silence before any text TX.
        tail = b''
        until = time.monotonic()+25
        while (left := until-time.monotonic()) > 0:
            data = self.link.read_available(min(.25, left))
            if not data:
                continue
            tail = (tail+data)[-len(CLOSED):]
            if tail == CLOSED:
                more = self.link.read_available(.08)
                if not more:
                    self.phase = 'done'
                    return
                tail = (tail+more)[-len(CLOSED):]
        raise TimeoutError('HF6853 · 未确认退出透传，长按返回键回到串口调试 / '
                           'bridge close timeout, hold BACK · RX '+tail.hex(' '))

    def listen(self):
        self.send(b'hf bridge rx\r')
        self.expect(b'OK HF BRIDGE RX 115200\r\n', '备份监听 / backup RX', 5)
        self.phase = 'rx'

    def handle(self, action, data):
        require(not data or action in ('hf-sector', 'hf-target', 'hf-update-full'), 'invalid request size')
        if action == 'hf-versions' and self.phase == 'console':
            return self.versions()
        if action == 'hf-request' and self.phase == 'console':
            return self.request()
        if action == 'hf-grant' and self.phase == 'menu':
            self.expect(b'OK HF BRIDGE FLASH 115200\r\n', '机身确认 / MENU grant', 23)
            self.expires = time.monotonic()+26
            self.phase = 'granted'
        elif action == 'hf-identify' and self.phase == 'granted':
            self.current = self.identify()
            self.start_by = time.monotonic()+2
            self.phase = 'checked'
            return struct.pack('<I', self.current)
        elif action in ('hf-target', 'hf-update-full') and self.phase == 'checked':
            self.target(data, action == 'hf-update-full')
        elif action == 'hf-sector' and self.phase == 'writing':
            self.sector(data)
        elif action == 'hf-verify' and self.phase == 'writing':
            require(self.index == len(self.plan), 'incomplete transfer')
            self.quiet()
            crc = self.crc()
            require(crc == self.target_crc, '写后 CRC 不符 / final CRC mismatch')
            self.phase = 'verified'
            return struct.pack('<I', crc)
        elif action == 'hf-finish' and self.phase in ('checked','verified'):
            self.finish()
        elif action == 'hf-rx' and self.phase == 'done' and self.target_crc in (READER, READER2, READER_SYNC, READER_YSF, READER_DN, READER_DRIVE, READER_REDUCED):
            self.listen()
        elif action == 'hf-resume' and self.phase == 'console':
            self.sync()
            self.listen()
        elif action == 'hf-data' and self.phase == 'rx':
            # Batch UART fragments to keep up with the continuous 115200 stream.
            buf = bytearray()
            end = time.monotonic()+.24
            while len(buf)<8192 and (left := end-time.monotonic())>0:
                chunk = self.link.read_available(left)
                if not chunk:
                    break
                buf.extend(chunk)
            return bytes(buf)
        else:
            raise ValueError('HF6853 · 非法操作顺序 / invalid operation sequence')
        return b''

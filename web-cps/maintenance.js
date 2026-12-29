'use strict';
// Guided Dumper backup, PTT firmware flasher/restorer, and safe SPI NOR codeplug extraction.
const PTT_APP_BASE = 0x08002800;
const PTT_SRAM_START = 0x20000000;
const PTT_SRAM_END = 0x2000C000;
const PTT_BLOCK_SIZE = 1024;
const PTT_BLOCK_COUNT = 246;
const PTT_APP_SIZE = PTT_BLOCK_SIZE * PTT_BLOCK_COUNT;
const PTT_CONNECT = Uint8Array.of(0x39, 0x33, 0x05, 0x10, 0xc7);
const PTT_ERASE_APP = Uint8Array.of(0x39, 0x33, 0x05, 0x55, 0x0c);
const PTT_HANDSHAKE_RESTARTS = 8;

const DUMPER_REGIONS = [
  {id: 1, name: 'mcu-flash.bin',
    labelZh: '主控 Flash（含 10 KiB Bootloader）', labelEn: 'MCU Internal Flash (includes 10 KiB Bootloader)',
    estZh: '约 25 秒', estEn: '~25 s'},
  {id: 3, name: 'at32-boot-memory.bin',
    labelZh: 'AT32 系统启动存储器（20 KiB）', labelEn: 'AT32 System Boot Memory (20 KiB)',
    estZh: '约 2 秒', estEn: '~2 s'},
  {id: 4, name: 'at32-user-data.bin',
    labelZh: 'AT32 用户系统数据（512 B）', labelEn: 'AT32 User System Data (512 B)',
    estZh: '< 1 秒', estEn: '< 1 s'},
  {id: 2, name: 'spi-nor.bin',
    labelZh: '外置 SPI NOR 全片（含射频校准、字库、码表、语音）', labelEn: 'External SPI NOR Full Dump (RF calibration, fonts, codeplug, voice)',
    estZh: '16 MiB 约 25 分钟', estEn: '~25 min for 16 MiB'}
];
function dumperStatusText(code) {
  const map = {
    1: t('请求格式无效', 'Bad request'),
    2: t('读取地址超出范围', 'Address range unavailable'),
    3: t('设备读取失败（访问故障）', 'Device read fault'),
    4: t('请求 CRC-32 校验失败', 'Request CRC-32 mismatch')
  };
  return map[code] || t('设备返回错误码 ' + code, 'Device error status ' + code);
}

// Standard IEEE 802.3 CRC-32 (matches Python zlib.crc32 and dumper-restorer/src/main.c).
const CRC32_TABLE = (() => {
  const table = new Uint32Array(256);
  for (let i = 0; i < 256; i++) {
    let c = i;
    for (let b = 0; b < 8; b++) c = (c >>> 1) ^ ((c & 1) ? 0xedb88320 : 0);
    table[i] = c >>> 0;
  }
  return table;
})();

function crc32(bytes, seed = 0) {
  let c = (seed ^ 0xffffffff) >>> 0;
  for (let i = 0; i < bytes.length; i++) c = CRC32_TABLE[(c ^ bytes[i]) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}

// Pure-JS SHA-256 so verification works identically on file:// and http://127.0.0.1.
const SHA256_K = Uint32Array.of(
  0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
  0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
  0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
  0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
  0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
  0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
  0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
  0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
);

function sha256Hex(bytes) {
  let h0 = 0x6a09e667, h1 = 0xbb67ae85, h2 = 0x3c6ef372, h3 = 0xa54ff53a;
  let h4 = 0x510e527f, h5 = 0x9b05688c, h6 = 0x1f83d9ab, h7 = 0x5be0cd19;
  const len = bytes.length;
  const paddedLen = ((len + 9 + 63) & ~63);
  const buf = new Uint8Array(paddedLen);
  buf.set(bytes);
  buf[len] = 0x80;
  const dv = new DataView(buf.buffer);
  const bitHi = Math.floor(len / 0x20000000);
  const bitLo = (len << 3) >>> 0;
  dv.setUint32(paddedLen - 8, bitHi, false);
  dv.setUint32(paddedLen - 4, bitLo, false);
  const w = new Uint32Array(64);
  for (let off = 0; off < paddedLen; off += 64) {
    for (let i = 0; i < 16; i++) w[i] = dv.getUint32(off + i * 4, false);
    for (let i = 16; i < 64; i++) {
      const s0 = ((w[i - 15] >>> 7) | (w[i - 15] << 25)) ^ ((w[i - 15] >>> 18) | (w[i - 15] << 14)) ^ (w[i - 15] >>> 3);
      const s1 = ((w[i - 2] >>> 17) | (w[i - 2] << 15)) ^ ((w[i - 2] >>> 19) | (w[i - 2] << 13)) ^ (w[i - 2] >>> 10);
      w[i] = (w[i - 16] + s0 + w[i - 7] + s1) >>> 0;
    }
    let a = h0, b = h1, c = h2, d = h3, e = h4, f = h5, g = h6, h = h7;
    for (let i = 0; i < 64; i++) {
      const S1 = ((e >>> 6) | (e << 26)) ^ ((e >>> 11) | (e << 21)) ^ ((e >>> 25) | (e << 7));
      const ch = (e & f) ^ (~e & g);
      const t1 = (h + S1 + ch + SHA256_K[i] + w[i]) >>> 0;
      const S0 = ((a >>> 2) | (a << 30)) ^ ((a >>> 13) | (a << 19)) ^ ((a >>> 22) | (a << 10));
      const maj = (a & b) ^ (a & c) ^ (b & c);
      const t2 = (S0 + maj) >>> 0;
      h = g; g = f; f = e; e = (d + t1) >>> 0;
      d = c; c = b; b = a; a = (t1 + t2) >>> 0;
    }
    h0 = (h0 + a) >>> 0; h1 = (h1 + b) >>> 0; h2 = (h2 + c) >>> 0; h3 = (h3 + d) >>> 0;
    h4 = (h4 + e) >>> 0; h5 = (h5 + f) >>> 0; h6 = (h6 + g) >>> 0; h7 = (h7 + h) >>> 0;
  }
  return [h0, h1, h2, h3, h4, h5, h6, h7].map(x => x.toString(16).padStart(8, '0')).join('');
}

function hexWord(n) { return '0x' + (n >>> 0).toString(16).toUpperCase().padStart(8, '0'); }
function formatBytes(n) {
  if (n >= 1024 * 1024) return (n / (1024 * 1024)).toFixed(n % (1024 * 1024) ? 2 : 0) + ' MiB';
  if (n >= 1024) return (n / 1024).toFixed(n % 1024 ? 1 : 0) + ' KiB';
  return n + ' B';
}
function decodeBase64(b64) {
  const bin = atob(b64.replace(/\s+/g, ''));
  const out = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
  return out;
}

// Parse Intel HEX (strictly contiguous application starting at 0x08002800).
function parseIntelHex(text) {
  let upper = 0, eof = false;
  const segments = [];
  const lines = text.replace(/\r\n?/g, '\n').split('\n');
  for (let idx = 0; idx < lines.length; idx++) {
    const line = lines[idx].trim();
    if (!line) continue;
    check(!eof && line.startsWith(':') && line.length >= 11 && line.length % 2 === 1,
      t('Intel HEX 第 ' + (idx + 1) + ' 行格式错误', 'Invalid Intel HEX record on line ' + (idx + 1)));
    const rec = new Uint8Array((line.length - 1) / 2);
    let sum = 0;
    for (let i = 0; i < rec.length; i++) {
      const v = parseInt(line.slice(1 + i * 2, 3 + i * 2), 16);
      check(!Number.isNaN(v), t('Intel HEX 第 ' + (idx + 1) + ' 行包含非十六进制字符', 'Non-hex character on Intel HEX line ' + (idx + 1)));
      rec[i] = v;
      sum = (sum + v) & 0xff;
    }
    check(rec.length === rec[0] + 5 && sum === 0,
      t('Intel HEX 第 ' + (idx + 1) + ' 行长度或校验和错误', 'Bad length or checksum on Intel HEX line ' + (idx + 1)));
    const offset = (rec[1] << 8) | rec[2];
    const kind = rec[3];
    const data = rec.subarray(4, 4 + rec[0]);
    if (kind === 0) {
      segments.push({addr: ((upper << 16) + offset) >>> 0, data});
    } else if (kind === 4 && offset === 0 && data.length === 2) {
      upper = (data[0] << 8) | data[1];
    } else if (kind === 5 && offset === 0 && data.length === 4) {
      continue;
    } else if (kind === 1 && offset === 0 && data.length === 0) {
      eof = true;
    } else {
      throw Error(t('Intel HEX 第 ' + (idx + 1) + ' 行包含不支持的记录类型', 'Unsupported Intel HEX record type on line ' + (idx + 1)));
    }
  }
  check(eof && segments.length > 0, t('Intel HEX 缺少有效数据或 EOF 记录', 'Intel HEX is missing data or EOF record'));
  segments.sort((a, b) => a.addr - b.addr);
  if (segments[0].addr === 0x08000000) {
    throw Error(t(
      '拒绝含 Bootloader（0x08000000）的全片 HEX。请使用从 0x08002800 开始的应用镜像（如完整的原厂应用 HEX）。',
      'Rejected full-chip HEX starting at Bootloader 0x08000000. Use a complete application image starting at 0x08002800.'
    ));
  }
  check(segments[0].addr === PTT_APP_BASE,
    t('HEX 起始地址为 ' + hexWord(segments[0].addr) + '，必须严格从 0x08002800 开始',
      'HEX starts at ' + hexWord(segments[0].addr) + '; must start strictly at 0x08002800'));
  let total = 0;
  for (const s of segments) {
    check(s.addr === PTT_APP_BASE + total,
      t('HEX 应用数据在 ' + hexWord(s.addr) + ' 处不连续', 'Non-contiguous HEX data at ' + hexWord(s.addr)));
    total += s.data.length;
  }
  check(total <= PTT_APP_SIZE,
    t('应用镜像超过 246 KiB 上限（' + total + ' B）', 'Application image exceeds 246 KiB limit (' + total + ' B)'));
  const raw = new Uint8Array(total);
  let pos = 0;
  for (const s of segments) { raw.set(s.data, pos); pos += s.data.length; }
  return raw;
}

function parseApplicationImage(name, bytes, kind = 'firmware') {
  check(bytes instanceof Uint8Array && bytes.length >= 8, t('镜像文件过小', 'Image file is too small'));
  const lower = (name || '').toLowerCase();
  const looksHex = lower.endsWith('.hex') || (bytes[0] === 0x3a && bytes.every(b => b === 10 || b === 13 || (b >= 32 && b <= 126)));
  const raw = looksHex ? parseIntelHex(new TextDecoder('ascii').decode(bytes)) : bytes.slice();
  check(raw.length >= 8 && raw.length <= PTT_APP_SIZE,
    t('应用镜像长度须在 8 B 至 246 KiB 之间，当前为 ' + raw.length + ' B',
      'Application image must be between 8 B and 246 KiB (got ' + raw.length + ' B)'));
  if (kind === 'dumper') {
    check(raw.length <= 2048,
      t('Dumper 镜像超过单扇区 2 KiB 限制（' + raw.length + ' B）', 'Dumper image exceeds 2 KiB single-sector limit (' + raw.length + ' B)'));
  }
  const dv = new DataView(raw.buffer, raw.byteOffset, raw.byteLength);
  const stack = dv.getUint32(0, true);
  const reset = dv.getUint32(4, true);
  check(stack % 8 === 0 && stack > PTT_SRAM_START && stack < PTT_SRAM_END,
    t('初始栈指针 MSP ' + hexWord(stack) + ' 超出 Bootloader 允许范围（需 8 字节对齐且 < 0x2000C000）',
      'Initial MSP ' + hexWord(stack) + ' is outside Bootloader bounds (must be 8-byte aligned and < 0x2000C000)'));
  const entry = (reset & ~1) >>> 0;
  check((reset & 1) === 1 && entry >= PTT_APP_BASE && entry < PTT_APP_BASE + raw.length,
    t('Thumb 复位向量 ' + hexWord(reset) + ' 不在应用镜像范围内',
      'Thumb reset vector ' + hexWord(reset) + ' is outside the application image'));
  const payload = new Uint8Array(PTT_APP_SIZE);
  payload.set(raw);
  return {
    name: name || (kind === 'dumper' ? 'dmuv4r-dumper.bin' : 'dmuv4r-firmware.bin'),
    format: looksHex ? 'Intel HEX' : 'RAW BIN',
    raw,
    payload,
    stack,
    reset,
    sha256: sha256Hex(raw),
    payloadSha256: sha256Hex(payload)
  };
}

function pttBlockFrame(payload, offset) {
  const frame = new Uint8Array(PTT_BLOCK_SIZE + 4);
  frame[0] = 0x57;
  frame[1] = (offset >> 8) & 0xff;
  frame[2] = offset & 0xff;
  frame.set(payload.subarray(offset, offset + PTT_BLOCK_SIZE), 3);
  let sum = 0;
  for (let i = 0; i < PTT_BLOCK_SIZE + 3; i++) sum = (sum + frame[i]) & 0xff;
  frame[PTT_BLOCK_SIZE + 3] = (sum + 0x46) & 0xff;
  return frame;
}

// Store-mode PKZIP builder (no external libraries, exact CRC-32 per file).
function buildZip(entries) {
  const enc = new TextEncoder();
  const localParts = [];
  const centralParts = [];
  let offset = 0;
  for (const item of entries) {
    const nameBytes = enc.encode(item.name);
    const data = item.data;
    const sum = crc32(data);
    const local = new Uint8Array(30 + nameBytes.length);
    const ldv = new DataView(local.buffer);
    ldv.setUint32(0, 0x04034b50, true);
    ldv.setUint16(4, 20, true);
    ldv.setUint16(6, 0x0800, true); // UTF-8 filename flag
    ldv.setUint16(8, 0, true);      // store (no compression)
    ldv.setUint32(14, sum, true);
    ldv.setUint32(18, data.length, true);
    ldv.setUint32(22, data.length, true);
    ldv.setUint16(26, nameBytes.length, true);
    local.set(nameBytes, 30);
    localParts.push(local, data);

    const central = new Uint8Array(46 + nameBytes.length);
    const cdv = new DataView(central.buffer);
    cdv.setUint32(0, 0x02014b50, true);
    cdv.setUint16(4, 20, true);
    cdv.setUint16(6, 20, true);
    cdv.setUint16(8, 0x0800, true);
    cdv.setUint16(10, 0, true);
    cdv.setUint32(16, sum, true);
    cdv.setUint32(20, data.length, true);
    cdv.setUint32(24, data.length, true);
    cdv.setUint16(28, nameBytes.length, true);
    cdv.setUint32(42, offset, true);
    central.set(nameBytes, 46);
    centralParts.push(central);
    offset += local.length + data.length;
  }
  const centralSize = centralParts.reduce((a, b) => a + b.length, 0);
  const eocd = new Uint8Array(22);
  const edv = new DataView(eocd.buffer);
  edv.setUint32(0, 0x06054b50, true);
  edv.setUint16(8, entries.length, true);
  edv.setUint16(10, entries.length, true);
  edv.setUint32(12, centralSize, true);
  edv.setUint32(16, offset, true);
  const total = offset + centralSize + eocd.length;
  const out = new Uint8Array(total);
  let pos = 0;
  for (const p of [...localParts, ...centralParts, eocd]) { out.set(p, pos); pos += p.length; }
  return out;
}

// Extract ONLY safe writable Web CPS v3 codeplug partitions from an external SPI NOR dump.
// Calibration (0x000000-0x001FFF) and fonts/pinyin (0x164000-0x251FFF) are never touched.
function extractCodeplugFromSpiNor(bytes) {
  check(bytes instanceof Uint8Array && bytes.length >= 0x0cb000,
    t('SPI NOR 文件过小，至少需要包含完整码表区域（>= 812 KiB，完整备份为 16 MiB）',
      'SPI NOR file is too small (needs >= 812 KiB covering codeplug partitions; full backup is 16 MiB)'));
  const out = new Uint8Array(ZONE_SIZE);
  out.set(bytes.subarray(0x002000, 0x003000), 0);                  // sector 0: primary settings
  out.set(bytes.subarray(0x004000, 0x010000), 1 * SECTOR);         // sectors 1..12: 1024 channels
  out.set(bytes.subarray(0x05e000, 0x092000), 13 * SECTOR);        // sectors 13..64: DMR contacts
  out.set(bytes.subarray(0x0c6000, 0x0cb000), 65 * SECTOR);        // sectors 65..69: DMR RX groups
  out.set(bytes.subarray(0x01e000, 0x03e000), 70 * SECTOR);        // sectors 70..101: 250 zones
  return out;
}

// Low-level Web Serial byte reader with leftover buffer (safe for multi-chunk reads).
class RawWebSerial {
  constructor(port) {
    this.port = port;
    this.buf = new Uint8Array(0);
    this.pending = null;
  }
  async open() {
    this.buf = new Uint8Array(0);
    this.pending = null;
    await this.port.open({baudRate: 115200, bufferSize: 8192});
    this.reader = this.port.readable.getReader();
    this.writer = this.port.writable.getWriter();
  }
  async close() {
    this.buf = new Uint8Array(0);
    this.pending = null;
    await this.reader?.cancel().catch(() => {});
    this.reader?.releaseLock();
    this.writer?.releaseLock();
    this.reader = null;
    this.writer = null;
    await this.port.close().catch(() => {});
  }
  async readChunk(timeoutMs) {
    const read = this.pending || this.reader.read();
    let timer;
    const result = await Promise.race([
      read,
      new Promise(resolve => { timer = setTimeout(() => resolve(null), timeoutMs); })
    ]);
    clearTimeout(timer);
    if (!result) {
      this.pending = read;
      return null;
    }
    this.pending = null;
    check(!result.done, t('串口连接已断开', 'Serial connection closed'));
    return result.value;
  }
  async drain(timeoutMs = 80) {
    this.buf = new Uint8Array(0);
    let total = 0;
    const sample = [];
    const until = performance.now() + 600;
    while (total < 4096 && performance.now() < until) {
      const chunk = await this.readChunk(timeoutMs);
      if (!chunk) return {total, sample};
      total += chunk.length;
      if (sample.length < 64) sample.push(...chunk.subarray(0, 64 - sample.length));
    }
    return {total, sample, active: true};
  }
  async write(bytes) {
    await this.writer.write(bytes);
  }
  async readExact(size, timeoutMs, label) {
    const out = new Uint8Array(size);
    let n = 0;
    if (this.buf.length) {
      const take = Math.min(size, this.buf.length);
      out.set(this.buf.subarray(0, take), 0);
      this.buf = this.buf.subarray(take);
      n = take;
    }
    const deadline = performance.now() + timeoutMs;
    while (n < size) {
      const remain = Math.max(1, deadline - performance.now());
      const chunk = await this.readChunk(remain);
      check(chunk, t(label + '超时（已收到 ' + n + '/' + size + ' 字节）', label + ' timed out (' + n + '/' + size + ' bytes)'));
      const need = size - n;
      if (chunk.length <= need) {
        out.set(chunk, n);
        n += chunk.length;
      } else {
        out.set(chunk.subarray(0, need), n);
        this.buf = chunk.subarray(need);
        n = size;
      }
    }
    return out;
  }
}

function isPl2303Port(port) {
  try {
    const info = port?.getInfo?.();
    return info?.usbVendorId === 0x067b && info?.usbProductId === 0x2303;
  } catch { return false; }
}

function isMacOs() {
  return /mac/i.test(navigator.userAgentData?.platform || navigator.platform || navigator.userAgent || '');
}

function pl2303WebSerialHint(port) {
  if (!isPl2303Port(port)) return '';
  if (isMacOs()) {
    return t(
      '（检测到 macOS + PL2303 串口芯片：Chrome Web Serial 在 macOS 上通过 IOSSIOSPEED 设置波特率，会直接导致 macOS 内置 PL2303 驱动波特率错乱并假死，无法通过浏览器直连。请直接改用发布包内的本机串口代理：双击 web-cps/reconnect.command 或终端运行 python3 web-cps/local.py，使用标准 POSIX termios 且自动恢复 PL2303）',
      ' (macOS + PL2303 detected: Chrome Web Serial uses IOSSIOSPEED on macOS, which corrupts baud rate and wedges macOS\'s built-in PL2303 driver. Direct browser Web Serial will not work with this adapter on macOS — use the bundled local serial bridge instead: double-click web-cps/reconnect.command or run "python3 web-cps/local.py")'
    );
  }
  return t(
    '（检测到 PL2303 串口：若持续无响应，请拔插 USB 编程线重试，或改用本机串口代理 python3 web-cps/local.py）',
    ' (PL2303 detected: if it stays unresponsive, replug the USB cable or run python3 web-cps/local.py)'
  );
}

class PttFlasher {
  constructor(port) { this.io = new RawWebSerial(port); }
  async handshakeOnce(report) {
    let sawAck = false;
    try {
      await delay(50);
      const idle = await this.io.drain(80);
      if (idle.active) {
        if (idle.sample.length >= 64 && idle.sample.every(b => b === idle.sample[0])) {
          const bHex = idle.sample[0].toString(16).padStart(2, '0');
          throw Error(t(
            '握手前串口持续收到重复字节 0x' + bHex + '，请重插编程线或改用本机串口代理。',
            'Stuck serial RX receiving repeated 0x' + bHex + ' before handshake. Replug cable or use local.py.'
          ));
        }
        throw Error(t(
          '握手前串口持续有数据输出，请确认电台处于 PTT 升级模式（按住 PTT 开机，绿灯亮后松开 PTT）。',
          'Active serial traffic before handshake. Ensure radio is in PTT upgrade mode (hold PTT at power-on, release when green LED lights).'
        ));
      }
      let acks = 0, restarts = 0;
      while (acks < 3) {
        report(t('PTT 握手', 'PTT handshake'), acks + 1, 3);
        this.io.buf = new Uint8Array(0);
        await this.io.write(PTT_CONNECT);
        const reply = (await this.io.readExact(1, 3000, t('PTT 握手 ' + (acks + 1) + '/3', 'PTT handshake ' + (acks + 1) + '/3')))[0];
        if (reply === 0x06) {
          sawAck = true;
          acks++;
          await delay(50);
          check(this.io.buf.length === 0, t('PTT 握手确认后收到多余数据', 'Unexpected extra bytes after CONNECT ACK'));
        } else if (reply === 0xff && restarts < PTT_HANDSHAKE_RESTARTS) {
          restarts++;
          acks = 0;
          await delay(150);
        } else {
          const rHex = reply.toString(16).padStart(2, '0');
          throw Error(t(
            'PTT 握手失败，收到 0x' + rHex + (sawAck ? '' : '（未发送擦除指令，请确认进入 PTT 升级模式并已松开 PTT）'),
            'PTT handshake failed, received 0x' + rHex + (sawAck ? '' : ' (no erase sent; verify PTT upgrade mode and release PTT)')
          ));
        }
      }
    } catch (err) {
      err.retryableBeforeAck = !sawAck;
      throw err;
    }
  }
  async flash(payload, report) {
    check(payload.length === PTT_APP_SIZE, t('PTT 镜像必须为 246 KiB', 'PTT image must be exactly 246 KiB'));
    let opened = false;
    try {
      for (let attempt = 0; attempt < 2; attempt++) {
        await this.io.open();
        opened = true;
        try {
          await this.handshakeOnce(report);
          break;
        } catch (err) {
          if (attempt === 0 && err.retryableBeforeAck) {
            await this.io.close();
            opened = false;
            report(t('PTT 握手无响应，重新打开串口重试一次…', 'No PTT handshake reply; reopening port once…'), 1, 3);
            await delay(300);
            continue;
          }
          if (err.retryableBeforeAck) {
            throw Error(err.message + pl2303WebSerialHint(this.io.port));
          }
          throw err;
        }
      }
      report(t('正在擦除应用区 0x08002800–0x0803FFFF（最多约 45 秒）', 'Erasing application Flash 0x08002800–0x0803FFFF (up to 45 s)'), 0, PTT_BLOCK_COUNT);
      await this.io.write(PTT_ERASE_APP);
      const eraseReply = (await this.io.readExact(1, 45000, t('擦除应用区', 'Application erase')))[0];
      check(eraseReply === 0x06, t('擦除应用区失败，收到 0x', 'Application erase failed, received 0x') + eraseReply.toString(16).padStart(2, '0'));
      for (let i = 0; i < PTT_BLOCK_COUNT; i++) {
        await this.io.write(pttBlockFrame(payload, i * PTT_BLOCK_SIZE));
        const bReply = (await this.io.readExact(1, 4000, t('写入应用块 ' + (i + 1) + '/' + PTT_BLOCK_COUNT, 'Write block ' + (i + 1) + '/' + PTT_BLOCK_COUNT)))[0];
        check(bReply === 0x06, t(
          '写入应用块 ' + (i + 1) + '/' + PTT_BLOCK_COUNT + ' 失败，收到 0x' + bReply.toString(16).padStart(2, '0') + '。请重新进入 PTT 升级模式从头重试。',
          'Block ' + (i + 1) + '/' + PTT_BLOCK_COUNT + ' write failed (0x' + bReply.toString(16).padStart(2, '0') + '). Re-enter PTT upgrade mode and retry from block 1.'
        ));
        report(t('写入应用块', 'Writing block'), i + 1, PTT_BLOCK_COUNT);
      }
    } finally {
      if (opened) await this.io.close();
    }
  }
}

function buildDumperRequest(region, offset = 0, size = 0) {
  const pkt = new Uint8Array(16);
  const dv = new DataView(pkt.buffer);
  pkt.set([0x44, 0x4d, 0x55, 0x31], 0); // "DMU1"
  dv.setUint32(4, offset, true);
  dv.setUint16(8, size, true);
  pkt[10] = region;
  pkt[11] = 0;
  dv.setUint32(12, crc32(pkt.subarray(0, 12)), true);
  return pkt;
}

function parseDumperReply(header, body, region, offset, expectedSize) {
  const hdv = new DataView(header.buffer, header.byteOffset, header.byteLength);
  const magic = String.fromCharCode(header[0], header[1], header[2], header[3]);
  const retOffset = hdv.getUint32(4, true);
  const length = hdv.getUint16(8, true);
  const retRegion = header[10];
  const status = header[11];
  check(magic === 'DMB1' && retOffset === offset && retRegion === region && length <= PTT_BLOCK_SIZE,
    t('Dumper 回复头不匹配', 'Dumper response header mismatch'));
  const combined = new Uint8Array(12 + length);
  combined.set(header, 0);
  combined.set(body.subarray(0, length), 12);
  const bdv = new DataView(body.buffer, body.byteOffset, body.byteLength);
  const gotCrc = bdv.getUint32(length, true);
  check(crc32(combined) === gotCrc, t('Dumper 数据块 CRC-32 校验失败', 'Dumper block CRC-32 mismatch'));
  if (status) throw Error(dumperStatusText(status));
  const want = region ? expectedSize : 32;
  check(length === want, t('Dumper 回复长度不匹配（预期 ' + want + '，实际 ' + length + '）', 'Dumper response length mismatch (expected ' + want + ', got ' + length + ')'));
  return body.subarray(0, length);
}

function parseDumperInfo(bytes) {
  check(bytes.length === 32, t('Dumper 设备信息长度错误', 'Invalid Dumper info length'));
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const main = dv.getUint32(0, true), nor = dv.getUint32(4, true);
  const boot = dv.getUint32(8, true), user = dv.getUint32(12, true);
  const jedec = dv.getUint32(16, true);
  const validNor = nor === 0 || (nor >= (1 << 20) && nor <= (1 << 26) && (nor & (nor - 1)) === 0);
  check([0, 65536, 131072, 262144].includes(main) && validNor && boot === 20480 && user === 512,
    t('读取到异常的芯片存储几何尺寸：', 'Unexpected memory geometry: ') + [main, nor, boot, user].join(', '));
  const uidBytes = bytes.subarray(20, 32);
  const uid = Array.from(uidBytes, b => b.toString(16).padStart(2, '0')).join('');
  return {
    uid,
    jedec: jedec.toString(16).padStart(6, '0'),
    sizes: {
      'mcu-flash.bin': main,
      'spi-nor.bin': nor,
      'at32-boot-memory.bin': boot,
      'at32-user-data.bin': user
    }
  };
}

class DumperClient {
  constructor(port) { this.io = new RawWebSerial(port); }
  async open() { await this.io.open(); }
  async close() { await this.io.close(); }
  async request(region, offset = 0, size = 0) {
    const pkt = buildDumperRequest(region, offset, size);
    for (let attempt = 0; attempt < 3; attempt++) {
      try {
        this.io.buf = new Uint8Array(0);
        await this.io.write(pkt);
        const header = await this.io.readExact(12, 2500, t('读取 Dumper 帧头', 'Read Dumper header'));
        const length = header[8] | (header[9] << 8);
        check(length <= PTT_BLOCK_SIZE, t('Dumper 回复块长度越界', 'Dumper block length out of range'));
        const body = await this.io.readExact(length + 4, 2500, t('读取 Dumper 数据块', 'Read Dumper payload'));
        return parseDumperReply(header, body, region, offset, size);
      } catch (err) {
        if (attempt === 2) {
          const hint = region === 0 ? pl2303WebSerialHint(this.io.port) : '';
          throw Error(t('区域 ' + region + ' 偏移 0x' + offset.toString(16) + '：', 'Region ' + region + ' at 0x' + offset.toString(16) + ': ') + err.message + hint);
        }
        await delay(150);
      }
    }
  }
}

async function runDumperBackup(client, selectedRegionIds, report, isCancelled) {
  await client.open();
  try {
    report(t('正在连接 Dumper 并读取芯片信息…', 'Connecting to Dumper and reading chip geometry…'), 0, 1);
    const info = parseDumperInfo(await client.request(0, 0, 0));
    const regions = DUMPER_REGIONS.filter(r => selectedRegionIds.includes(r.id));
    check(regions.length > 0, t('请至少选择一个要备份的区域', 'Select at least one region to back up'));
    const totalBytes = regions.reduce((acc, r) => acc + (info.sizes[r.name] || 0), 0);
    let doneBytes = 0;
    const files = [];
    const manifestFiles = {};
    const startedAt = performance.now();
    for (const reg of regions) {
      const size = info.sizes[reg.name];
      check(size > 0, t('设备未识别区域 ' + reg.name + '（返回长度为 0）', 'Device did not identify ' + reg.name + ' (size 0)'));
      const data = new Uint8Array(size);
      for (let off = 0; off < size; off += PTT_BLOCK_SIZE) {
        if (isCancelled()) throw Error(t('用户已取消备份（Dumper 为只读模式，电台未做任何修改）', 'Backup cancelled by user (Dumper is read-only; radio untouched)'));
        const chunkLen = Math.min(PTT_BLOCK_SIZE, size - off);
        const block = await client.request(reg.id, off, chunkLen);
        data.set(block, off);
        doneBytes += chunkLen;
        const elapsed = (performance.now() - startedAt) / 1000;
        const rate = elapsed > 0.5 ? doneBytes / elapsed : 0;
        const eta = rate > 0 ? Math.max(0, Math.round((totalBytes - doneBytes) / rate)) : 0;
        const etaText = eta >= 60 ? (Math.floor(eta / 60) + t(' 分 ', 'm ') + (eta % 60) + t(' 秒', 's')) : (eta + t(' 秒', 's'));
        report(t('备份 ', 'Backing up ') + reg.name + ' (' + formatBytes(off + chunkLen) + ' / ' + formatBytes(size) +
          (rate > 0 ? t(' · 预计剩余 ', ' · ETA ') + etaText : '') + ')', doneBytes, totalBytes);
      }
      const hash = sha256Hex(data);
      manifestFiles[reg.name] = {bytes: size, sha256: hash};
      files.push({name: reg.name, data});
    }
    const manifest = {
      tool: 'DM-UV4R Web CPS',
      version: (typeof RELEASE_BUNDLE !== 'undefined' && RELEASE_BUNDLE?.version) || 'source',
      createdAt: new Date().toISOString(),
      device: info,
      files: manifestFiles
    };
    const manifestBytes = new TextEncoder().encode(JSON.stringify(manifest, null, 2) + '\n');
    const zip = buildZip([{name: 'backup.json', data: manifestBytes}, ...files]);
    return {info, manifest, files, zip};
  } finally {
    await client.close();
  }
}

// Release bundle decoding & verification (populated only in release archives via release-bundle.js).
let cachedBundle = null;
function getReleaseBundle() {
  if (cachedBundle !== null) return cachedBundle;
  const raw = typeof RELEASE_BUNDLE !== 'undefined' ? RELEASE_BUNDLE : null;
  if (!raw || !raw.firmware || !raw.dumper) { cachedBundle = false; return false; }
  try {
    const fwBytes = decodeBase64(raw.firmware.base64);
    const dumpBytes = decodeBase64(raw.dumper.base64);
    check(sha256Hex(fwBytes) === raw.firmware.sha256, t('内置固件 SHA-256 校验失败', 'Bundled firmware SHA-256 mismatch'));
    check(sha256Hex(dumpBytes) === raw.dumper.sha256, t('内置 Dumper SHA-256 校验失败', 'Bundled Dumper SHA-256 mismatch'));
    cachedBundle = {
      version: raw.version,
      builtAt: raw.builtAt || '',
      firmware: parseApplicationImage(raw.firmware.name, fwBytes, 'firmware'),
      dumper: parseApplicationImage(raw.dumper.name, dumpBytes, 'dumper')
    };
  } catch (err) {
    cachedBundle = {error: err.message};
  }
  return cachedBundle;
}

const maintState = {
  acked: false,
  customDumper: null,
  customFirmware: null,
  selectedRegions: new Set([1, 3, 4, 2]),
  lastBackup: null,
  cancelFlag: false,
  running: false,
  progressText: '',
  progressValue: 0,
  progressMax: 1
};

async function acquireMaintenanceClient(kind) {
  check(!radio?.ready, t('请先点击右上角「断开」退出常规写频连接，再进入刷写或 Dumper 模式。', 'Click Disconnect at top-right before starting PTT flash or Dumper mode.'));
  if (localPort) {
    const path = $('#adapter').value;
    if (!path) {
      $('#maintPort')?.focus();
      throw Error(t('请先选择电台串口（上方下拉框或右上角串口列表）', 'Select your radio serial port first (dropdown above or top-right)'));
    }
    return kind === 'ptt' ? new LocalPttFlasher(path) : new LocalDumperClient(path);
  }
  check(navigator.serial, t('此环境无法使用 Web Serial，请用桌面 Chrome 或 Edge，或运行 python3 web-cps/local.py。', 'Web Serial is unavailable here. Use desktop Chrome/Edge or run python3 web-cps/local.py.'));
  const port = await navigator.serial.requestPort({});
  return kind === 'ptt' ? new PttFlasher(port) : new DumperClient(port);
}

function downloadBlob(bytes, filename, mime = 'application/octet-stream') {
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([bytes], {type: mime}));
  a.download = filename;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 2000);
}

function showFlashConfirm(image, title, stepsText, onConfirm) {
  const dlg = $('#flashDialog');
  $('#flashDialogTitle').textContent = title;
  $('#flashDialogDetails').textContent = [
    t('文件：', 'File: ') + image.name + ' (' + image.format + ')',
    t('应用大小：', 'App size: ') + formatBytes(image.raw.length) + t('（刷写补零至 246 KiB / 246 块）', ' (zero-padded to 246 KiB / 246 blocks)'),
    t('起始地址：0x08002800（仅擦写主控应用区，不触碰 Bootloader 与 SPI NOR）', 'Base address: 0x08002800 (erases app area only; Bootloader and SPI NOR untouched)'),
    t('初始 MSP：', 'Initial MSP: ') + hexWord(image.stack) + t('  ·  Reset 向量：', '  ·  Reset Vector: ') + hexWord(image.reset),
    t('应用 SHA-256：', 'App SHA-256: ') + image.sha256,
    '',
    stepsText
  ].join('\n');
  $('#flashCancel').onclick = () => dlg.close();
  $('#flashConfirm').onclick = () => { dlg.close(); onConfirm(); };
  dlg.showModal();
}

function setMaintProgress(label, n, total) {
  maintState.progressText = label + (total > 1 ? ' · ' + n + ' / ' + total : '');
  maintState.progressValue = n;
  maintState.progressMax = Math.max(1, total);
  notice(maintState.progressText + t('　请保持供电与串口连接', '  Keep power and cable connected'));
  const box = $('#maintProgress');
  if (box) {
    box.hidden = false;
    $('#maintProgressLabel').textContent = maintState.progressText;
    const bar = $('#maintProgressBar');
    bar.max = maintState.progressMax;
    bar.value = Math.min(maintState.progressValue, maintState.progressMax);
  }
}

async function runMaintTask(fn) {
  if (busy || maintState.running) return;
  maintState.running = true;
  maintState.cancelFlag = false;
  busy = true;
  $('header').inert = true;
  renderMaintenance();
  try {
    await fn();
  } catch (err) {
    const msg = err.name === 'NotFoundError' ? t('未选择串口。', 'No serial port selected.') : err.message;
    notice(msg, true);
  } finally {
    maintState.running = false;
    maintState.cancelFlag = false;
    busy = false;
    $('header').inert = false;
    renderMaintenance();
    status();
  }
}

function renderMaintenance() {
  const root = $('#maintenance');
  if (!root || page !== 'maintenance') return;
  const bundle = getReleaseBundle();
  const hasBundle = bundle && !bundle.error;
  const activeDumper = maintState.customDumper || (hasBundle ? bundle.dumper : null);
  const activeFirmware = maintState.customFirmware || (hasBundle ? bundle.firmware : null);
  const portBlocked = localPort && !$('#adapter').value;
  const cpsOnline = !!radio?.ready;
  const canFlash = maintState.acked && !maintState.running && !cpsOnline;
  const canDump = !maintState.running && !cpsOnline;
  const en = LANG === 'en';
  const localPortBar = localPort ? `
        <div class="${portBlocked ? 'maint-alert' : 'artifact-meta'} maint-port-bar">
          <strong>${en ? 'Local serial port:' : '本机串口：'}</strong>
          <select id="maintPort" ${maintState.running || cpsOnline ? 'disabled' : ''}></select>
          <button id="maintRefreshPorts" type="button" ${maintState.running || cpsOnline ? 'disabled' : ''}>${en ? 'Refresh Ports' : '刷新串口'}</button>
          ${portBlocked ? `<span>${en ? 'Select your radio serial port before running Steps 1–3.' : '请先选择电台串口后再执行步骤 1–3。'}</span>` : ''}
        </div>` : '';

  root.innerHTML = en ? `
    <div class="tools">
      <h2>Controller and Baseband Maintenance</h2>
      <small>${hasBundle ? 'Release bundle: ' + bundle.version + ' (controller & Web CPS version-matched)' : 'Source mode (run make release for bundled binaries, or pick local .bin / .hex files)'}</small>
    </div>
    <div class="maint-body">
      <div class="maint-card warning-card">
        <h3>⚠ Disclaimer & Flash Protection Boundaries (Read Before Proceeding)</h3>
        <ul>
          <li><strong>No warranty & risk:</strong> Licensed under MITNC-1.0 (<code>LicenseRef-MITNC-1.0</code>, MIT + No Claude source-available license; see <code>LICENSE</code>), work-in-progress, provided "AS IS" without warranty. Power loss, unstable cables, or hardware differences during flashing can leave the radio unbootable. You are responsible for compliance with local amateur radio regulations.</li>
          <li><strong>Version matching:</strong> This Web CPS matches the pre-built custom firmware and Dumper from the same release. Cross-version compatibility is not guaranteed.</li>
          <li><strong>Read-only protected regions (NEVER touched by PTT flashing):</strong> Radio Bootloader (<code>0x08000000–0x080027FF</code>), AT32 system boot memory (<code>0x1FFFA400–0x1FFFF3FF</code>), external SPI NOR factory RF calibration (<code>0x000000–0x001FFF</code>), and GBK fonts/pinyin (<code>0x164000–0x251FFF</code>).</li>
          <li><strong>Important:</strong> Flashing the Dumper via PTT upgrade mode overwrites the MCU application area (<code>0x08002800–0x0803FFFF</code>). Keep your own stock V3.16 application <code>.hex</code> if you want to restore stock firmware later (this project does not distribute vendor firmware).</li>
        </ul>
        <div class="backup-summary">
          <strong>Controller Dumper backup (CRC-32 per block, excludes HF6853):</strong>
          <ol>
            <li><code>spi-nor.bin</code> (typically 16 MiB): <strong>Critical!</strong> Per-unit factory RF calibration, GBK fonts, pinyin tables, voice prompts, channels, contacts, and settings.</li>
            <li><code>mcu-flash.bin</code> (256 KiB): Internal MCU Flash preserving your 10 KiB factory Bootloader (<code>0x08000000–0x080027FF</code>).</li>
            <li><code>at32-boot-memory.bin</code> (20 KiB) & <code>at32-user-data.bin</code> (512 B): Chip system boot memory and user option bytes.</li>
            <li><code>backup.json</code>: 96-bit MCU UID, SPI NOR JEDEC ID, sizes, and SHA-256 manifest.</li>
          </ol>
        </div>
        <label class="ack-check"><input type="checkbox" id="maintAck" ${maintState.acked ? 'checked' : ''} ${maintState.running ? 'disabled' : ''}>
          <span>I have read the disclaimer, protection boundaries, and backup contents, and accept the risks of flashing (required to unlock flash buttons)</span></label>
        ${localPortBar}
        ${!localPort ? '<p class="maint-alert"><strong>macOS + PL2303 users:</strong> Chrome Web Serial on macOS is incompatible with macOS\'s built-in PL2303 driver (<code>IOSSIOSPEED</code> corrupts baud rate and wedges the adapter). Do not open <code>index.html</code> directly — double-click <code>web-cps/reconnect.command</code> or run <code>python3 web-cps/local.py</code> instead (CH340/CP2102/FT232 or Windows/Linux work with Web Serial directly).</p>' : ''}
        ${cpsOnline ? '<p class="maint-alert">Normal CPS session is still connected. Click Disconnect at top-right before flashing or running Dumper.</p>' : ''}
        ${bundle && bundle.error ? '<p class="maint-alert">Bundled release verification failed: ' + bundle.error + '</p>' : ''}
      </div>

      <div id="maintProgress" class="maint-progress" ${maintState.running ? '' : 'hidden'}>
        <div class="maint-progress-row">
          <span id="maintProgressLabel">${maintState.progressText}</span>
          <button id="maintCancel" type="button" ${maintState.running ? '' : 'hidden'}>Cancel Read</button>
        </div>
        <progress id="maintProgressBar" max="${maintState.progressMax}" value="${maintState.progressValue}"></progress>
      </div>

      <div class="maint-grid">
        <div class="maint-card">
          <h3>Step 1 · Flash Read-Only Dumper (Prerequisite for Backup)</h3>
          <ol class="guide">
            <li>Power off the radio, connect the programming cable, and close other serial apps.</li>
            <li><strong>Hold PTT while powering on</strong>, then <strong>release PTT as soon as the green LED lights up</strong> (PTT upgrade mode).</li>
            <li>Click below to flash the 2 KiB read-only Dumper (Bootloader and SPI NOR remain untouched).</li>
          </ol>
          <p class="artifact-meta">${activeDumper
            ? 'Active Dumper: <strong>' + activeDumper.name + '</strong> (' + formatBytes(activeDumper.raw.length) + ' · SHA-256 <code>' + activeDumper.sha256.slice(0, 16) + '…</code>)'
            : 'No Dumper loaded. Select a local <code>dmuv4r-dumper.bin</code> or <code>.hex</code>.'}</p>
          <div class="actions">
            <button id="pickDumper" type="button" ${maintState.running ? 'disabled' : ''}>Select Local Dumper…</button>
            <button id="flashDumper" type="button" class="primary" ${canFlash && activeDumper ? '' : 'disabled'}>Step 1: Flash Dumper</button>
          </div>
        </div>

        <div class="maint-card">
          <h3>Step 2 · Boot Normally & Read Controller Backup</h3>
          <ol class="guide">
            <li>After Step 1 finishes, <strong>power off and power back on normally (do NOT hold PTT)</strong>.</li>
            <li>Verify the <strong>green LED blinks briefly</strong> (screen stays blank — this is expected in Dumper mode).</li>
            <li>Choose regions below and start backup. Reading is 100% read-only and cancellable; save the downloaded <code>.zip</code> safely.</li>
          </ol>
          <div class="region-list">
            ${DUMPER_REGIONS.map(r => `
              <label><input type="checkbox" data-region="${r.id}" ${maintState.selectedRegions.has(r.id) ? 'checked' : ''} ${maintState.running ? 'disabled' : ''}>
                <span><code>${r.name}</code> — ${r.labelEn} <small>(${r.estEn})</small></span></label>`).join('')}
          </div>
          <div class="actions">
            <button id="startBackup" type="button" class="primary" ${canDump && maintState.selectedRegions.size ? '' : 'disabled'}>Step 2: Connect Dumper & Back Up</button>
            <button id="downloadBackup" type="button" ${maintState.lastBackup && !maintState.running ? '' : 'disabled'}>Re-download Latest Backup (.zip)</button>
          </div>
          ${maintState.lastBackup ? `<p class="maint-ok">Last backup ready: UID <code>${maintState.lastBackup.info.uid}</code> · JEDEC <code>${maintState.lastBackup.info.jedec}</code> · ${maintState.lastBackup.files.length} image(s).</p>` : ''}
        </div>

        <div class="maint-card">
          <h3>Step 3 · Flash or Restore the Controller Application</h3>
          <ol class="guide">
            <li>After saving your backup, <strong>power off → hold PTT and power on → release PTT when green LED lights</strong>.</li>
            <li>Use the bundled matching firmware, or pick a local <code>.bin/.hex</code> (including your own stock V3.16 app <code>.hex</code>; full-chip HEX starting at <code>0x08000000</code> is rejected).</li>
            <li>Power cycle normally after flashing completes to verify boot.</li>
          </ol>
          <p class="artifact-meta">${activeFirmware
            ? 'Active Firmware: <strong>' + activeFirmware.name + '</strong> (' + formatBytes(activeFirmware.raw.length) + ' · MSP <code>' + hexWord(activeFirmware.stack) + '</code> · SHA-256 <code>' + activeFirmware.sha256.slice(0, 16) + '…</code>)'
            : 'No firmware loaded. Select a local <code>dmuv4r-dev-app.bin</code> / <code>.hex</code> or stock app <code>.hex</code>.'}</p>
          <div class="actions">
            <button id="pickFirmware" type="button" ${maintState.running ? 'disabled' : ''}>Select Local Firmware (.bin / .hex)…</button>
            ${maintState.customFirmware && hasBundle ? '<button id="resetFirmware" type="button">Use Bundled Firmware</button>' : ''}
            <button id="flashFirmware" type="button" class="primary" ${canFlash && activeFirmware ? '' : 'disabled'}>Step 3: Flash / Restore Firmware</button>
          </div>
        </div>

        <div class="maint-card">
          <h3>Step 4 · Safely Restore Codeplug from SPI NOR Backup</h3>
          <ol class="guide">
            <li>Extract settings, 1024 channels, zones (v3), DMR contacts and RX groups from an unzipped <code>spi-nor.bin</code>.</li>
            <li><strong>Safety guard:</strong> Only writable codeplug sectors are extracted; factory RF calibration (<code>0x000000–0x001FFF</code>) and fonts (<code>0x164000–0x251FFF</code>) are never modified.</li>
            <li>Connect & Read your radio first (Settings → PC programming), then import <code>spi-nor.bin</code> to review diffs and Write to Radio.</li>
          </ol>
          <div class="actions">
            <button id="restoreSpiCodeplug" type="button" ${maintState.running ? 'disabled' : ''}>Load Codeplug from spi-nor.bin…</button>
          </div>
        </div>
      </div>
    </div>` : `
    <div class="tools">
      <h2>主控与基带固件维护</h2>
      <small>${hasBundle ? '当前发布包版本：' + bundle.version + '（主控与 Web CPS 配套版本）' : '当前为源码模式（请运行 make release 生成配套包，或手动选择 .bin / .hex）'}</small>
    </div>
    <div class="maint-body">
      <div class="maint-card warning-card">
        <h3>⚠ 免责声明与存储保护边界（操作前必读）</h3>
        <ul>
          <li><strong>风险与无担保：</strong>本项目采用 MITNC-1.0（<code>LicenseRef-MITNC-1.0</code>，MIT + No Claude 源码可用协议，详见 <code>LICENSE</code>），处于持续开发阶段，按“原样”提供，不附带任何担保。刷机期间断电、串口线接触不良或硬件差异可能导致启动异常，用户须自行承担操作风险并遵守当地无线电法规。</li>
          <li><strong>版本匹配：</strong>本 Web CPS 与同版本发布的预编译固件/Dumper 配套使用，不承诺跨版本兼容。</li>
          <li><strong>只读保护区（PTT 刷写绝不触碰）：</strong>电台 Bootloader（<code>0x08000000–0x080027FF</code>）、AT32 系统启动区（<code>0x1FFFA400–0x1FFFF3FF</code>）、外置 SPI NOR 出厂射频校准（<code>0x000000–0x001FFF</code>）及 GBK 字库/拼音表（<code>0x164000–0x251FFF</code>）保持只读。</li>
          <li><strong>重要提示：</strong>通过 PTT 升级模式刷入 Dumper 会覆盖主控应用区（<code>0x08002800–0x0803FFFF</code>）。若日后需要恢复原厂系统，请自行保存好原厂 V3.16 应用 <code>.hex</code>（本项目不分发原厂镜像）。</li>
        </ul>
        <div class="backup-summary">
          <strong>主控 Dumper 备份（逐块校验 CRC-32，不含 HF6853 基带）：</strong>
          <ol>
            <li><code>spi-nor.bin</code>（常见 16 MiB）：<strong>最关键！</strong>包含本机唯一出厂射频校准、GBK 点阵字库、拼音表、提示语音、信道、联系人与设置。</li>
            <li><code>mcu-flash.bin</code>（256 KiB）：主控内部 Flash，完整保留 10 KiB 本机 Bootloader（<code>0x08000000–0x080027FF</code>）。</li>
            <li><code>at32-boot-memory.bin</code>（20 KiB）与 <code>at32-user-data.bin</code>（512 B）：芯片系统启动区与用户选项字节。</li>
            <li><code>backup.json</code>：96 位芯片 UID、SPI NOR JEDEC ID、各区大小与 SHA-256 校验清单。</li>
          </ol>
        </div>
        <label class="ack-check"><input type="checkbox" id="maintAck" ${maintState.acked ? 'checked' : ''} ${maintState.running ? 'disabled' : ''}>
          <span>我已阅读上述免责声明、保护区说明与备份内容，了解刷机风险（勾选后解锁刷写操作）</span></label>
        ${localPortBar}
        ${!localPort ? '<p class="maint-alert"><strong>macOS + PL2303 用户必看：</strong>Chrome Web Serial 在 macOS 上通过 <code>IOSSIOSPEED</code> 设置波特率，与 macOS 内置 PL2303 驱动不兼容（会直接导致波特率错乱并假死）。请勿直接浏览器打开 <code>index.html</code>，直接双击 <code>web-cps/reconnect.command</code> 或运行 <code>python3 web-cps/local.py</code> 使用本机串口代理（更换 CH340/CP2102/FT232 或在 Windows/Linux 下可直接浏览器直连）。</p>' : ''}
        ${cpsOnline ? '<p class="maint-alert">当前仍处于常规写频连接状态，请先点击右上角「断开」，再执行刷写或 Dumper 备份。</p>' : ''}
        ${bundle && bundle.error ? '<p class="maint-alert">内置发布包校验失败：' + bundle.error + '</p>' : ''}
      </div>

      <div id="maintProgress" class="maint-progress" ${maintState.running ? '' : 'hidden'}>
        <div class="maint-progress-row">
          <span id="maintProgressLabel">${maintState.progressText}</span>
          <button id="maintCancel" type="button" ${maintState.running ? '' : 'hidden'}>取消读取</button>
        </div>
        <progress id="maintProgressBar" max="${maintState.progressMax}" value="${maintState.progressValue}"></progress>
      </div>

      <div class="maint-grid">
        <div class="maint-card">
          <h3>步骤 1 · 刷写只读 Dumper（进入备份前置）</h3>
          <ol class="guide">
            <li>关闭电台电源，插好编程线，关闭其他占用串口的软件。</li>
            <li><strong>按住 PTT 键不放再开机</strong>，看到<strong>绿灯亮起后立刻松开 PTT</strong>（进入 PTT 升级模式）。</li>
            <li>点击下方按钮刷入 Dumper（仅写入应用区前 2 KiB，不触碰 Bootloader 与 SPI NOR）。</li>
          </ol>
          <p class="artifact-meta">${activeDumper
            ? '当前 Dumper：<strong>' + activeDumper.name + '</strong>（' + formatBytes(activeDumper.raw.length) + ' · SHA-256 <code>' + activeDumper.sha256.slice(0, 16) + '…</code>）'
            : '尚未加载 Dumper。请选择本地 <code>dmuv4r-dumper.bin</code> 或 <code>.hex</code>。'}</p>
          <div class="actions">
            <button id="pickDumper" type="button" ${maintState.running ? 'disabled' : ''}>选择本地 Dumper…</button>
            <button id="flashDumper" type="button" class="primary" ${canFlash && activeDumper ? '' : 'disabled'}>步骤 1：刷写 Dumper</button>
          </div>
        </div>

        <div class="maint-card">
          <h3>步骤 2 · 正常开机并读取主控备份</h3>
          <ol class="guide">
            <li>步骤 1 完成后，<strong>关闭电台，再正常开机（不要按 PTT）</strong>。</li>
            <li>观察到<strong>绿灯短闪一下</strong>即表示 Dumper 已就绪（此时屏幕黑屏属正常现象）。</li>
            <li>勾选备份区域并点击读取。读取全程只读，可随时取消；完成后下载标准 <code>.zip</code> 备份包并妥善异地保存。</li>
          </ol>
          <div class="region-list">
            ${DUMPER_REGIONS.map(r => `
              <label><input type="checkbox" data-region="${r.id}" ${maintState.selectedRegions.has(r.id) ? 'checked' : ''} ${maintState.running ? 'disabled' : ''}>
                <span><code>${r.name}</code> — ${r.labelZh} <small>（${r.estZh}）</small></span></label>`).join('')}
          </div>
          <div class="actions">
            <button id="startBackup" type="button" class="primary" ${canDump && maintState.selectedRegions.size ? '' : 'disabled'}>步骤 2：连接 Dumper 读取备份</button>
            <button id="downloadBackup" type="button" ${maintState.lastBackup && !maintState.running ? '' : 'disabled'}>重新下载最近备份 (.zip)</button>
          </div>
          ${maintState.lastBackup ? `<p class="maint-ok">最近备份完成：UID <code>${maintState.lastBackup.info.uid}</code> · JEDEC <code>${maintState.lastBackup.info.jedec}</code> · 共 ${maintState.lastBackup.files.length} 个镜像文件。</p>` : ''}
        </div>

        <div class="maint-card">
          <h3>步骤 3 · 刷写或恢复主控应用</h3>
          <ol class="guide">
            <li>确认已妥善保存备份后，<strong>关机 → 按住 PTT 开机 → 绿灯亮起后松开 PTT</strong> 进入 PTT 升级模式。</li>
            <li>使用本版本配套构建固件，或点击「选择本地固件」载入自编 <code>.bin/.hex</code> 或原厂 V3.16 应用 <code>.hex</code>（自动拒绝含 Bootloader 的全片 HEX）。</li>
            <li>刷写完成后关机并正常开机，等待绿灯与面板启动。</li>
          </ol>
          <p class="artifact-meta">${activeFirmware
            ? '当前固件：<strong>' + activeFirmware.name + '</strong>（' + formatBytes(activeFirmware.raw.length) + ' · MSP <code>' + hexWord(activeFirmware.stack) + '</code> · SHA-256 <code>' + activeFirmware.sha256.slice(0, 16) + '…</code>）'
            : '尚未加载固件。请选择本地 <code>dmuv4r-dev-app.bin</code> / <code>.hex</code> 或原厂应用 <code>.hex</code>。'}</p>
          <div class="actions">
            <button id="pickFirmware" type="button" ${maintState.running ? 'disabled' : ''}>选择本地固件 (.bin / .hex)…</button>
            ${maintState.customFirmware && hasBundle ? '<button id="resetFirmware" type="button">改回配套固件</button>' : ''}
            <button id="flashFirmware" type="button" class="primary" ${canFlash && activeFirmware ? '' : 'disabled'}>步骤 3：刷写 / 恢复固件</button>
          </div>
        </div>

        <div class="maint-card">
          <h3>步骤 4 · 从 SPI NOR 备份安全恢复码表</h3>
          <ol class="guide">
            <li>支持从备份包解压出的 <code>spi-nor.bin</code> 提取设置、1024 信道、区域（v3）、数字联系人与接收组。</li>
            <li><strong>安全保护：</strong>仅提取可写码表扇区，绝不触碰出厂校准（<code>0x000000–0x001FFF</code>）和字库（<code>0x164000–0x251FFF</code>）。</li>
            <li>先在顶部「连接并读取」当前电台（固件进入「设置 → 电脑写频」），再导入 <code>spi-nor.bin</code> 核对差异后点击顶部「写入电台」。</li>
          </ol>
          <div class="actions">
            <button id="restoreSpiCodeplug" type="button" ${maintState.running ? 'disabled' : ''}>从 spi-nor.bin 载入码表…</button>
          </div>
        </div>
      </div>
    </div>`;

  mountHF(!canDump || portBlocked);
  $('#maintAck').onchange = e => { maintState.acked = e.target.checked; renderMaintenance(); };
  if (localPort) {
    const adapter = $('#adapter');
    const mp = $('#maintPort');
    if (mp && adapter) {
      mp.replaceChildren(...[...adapter.options].map(o => new Option(o.text, o.value, false, o.value === adapter.value)));
      mp.value = adapter.value;
      mp.onchange = () => { adapter.value = mp.value; status(); renderMaintenance(); };
    }
    const mr = $('#maintRefreshPorts');
    if (mr) mr.onclick = () => { if (typeof refreshPorts === 'function') refreshPorts(); };
  }
  $('#maintCancel').onclick = () => { maintState.cancelFlag = true; notice(t('正在停止当前读取…', 'Cancelling current backup read…')); };
  for (const cb of root.querySelectorAll('input[data-region]')) {
    cb.onchange = () => {
      const id = Number(cb.dataset.region);
      if (cb.checked) maintState.selectedRegions.add(id); else maintState.selectedRegions.delete(id);
      renderMaintenance();
    };
  }
  $('#pickDumper').onclick = () => $('#dumperFile').click();
  $('#pickFirmware').onclick = () => $('#firmwareFile').click();
  $('#restoreSpiCodeplug').onclick = () => { if (replaceOK()) $('#spiRestoreFile').click(); };
  const resetBtn = $('#resetFirmware');
  if (resetBtn) resetBtn.onclick = () => { maintState.customFirmware = null; renderMaintenance(); };

  $('#flashDumper').onclick = () => {
    if (!activeDumper) return;
    showFlashConfirm(
      activeDumper,
      t('确认刷写只读 Dumper', 'Confirm Flashing Read-Only Dumper'),
      t(
        '请确认电台已进入 PTT 升级模式（按住 PTT 开机，绿灯亮起后已松开 PTT）。\n刷写完成后请关机再正常开机（不按 PTT），观察绿灯短闪后继续步骤 2。',
        'Ensure the radio is in PTT upgrade mode (hold PTT at power-on, release when green LED lights).\nAfter flashing, power cycle normally (no PTT), confirm brief green LED blink, then run Step 2.'
      ),
      () => runMaintTask(async () => {
        const flasher = await acquireMaintenanceClient('ptt');
        await flasher.flash(activeDumper.payload, setMaintProgress);
        notice(t(
          'Dumper 刷写完成（246/246）。请关机再正常开机（不要按 PTT），看到绿灯短闪后执行步骤 2 读取备份。',
          'Dumper flashed (246/246). Power off and boot normally (no PTT); once the green LED blinks briefly, proceed to Step 2.'
        ));
      })
    );
  };

  $('#startBackup').onclick = () => runMaintTask(async () => {
    const client = await acquireMaintenanceClient('dumper');
    const result = await runDumperBackup(
      client,
      [...maintState.selectedRegions],
      setMaintProgress,
      () => maintState.cancelFlag
    );
    maintState.lastBackup = result;
    const stamp = new Date().toISOString().replace(/[:.]/g, '-').slice(0, 19);
    const filename = 'DM-UV4R-backup-' + result.info.uid.slice(0, 8) + '-' + stamp + '.zip';
    downloadBlob(result.zip, filename, 'application/zip');
    notice(t(
      '备份完成并已触发下载：' + filename + '。请妥善保存后再进入步骤 3 刷写固件。',
      'Backup complete and download started: ' + filename + '. Store it safely before flashing firmware in Step 3.'
    ));
  });

  $('#downloadBackup').onclick = () => {
    if (!maintState.lastBackup) return;
    const filename = 'DM-UV4R-backup-' + maintState.lastBackup.info.uid.slice(0, 8) + '.zip';
    downloadBlob(maintState.lastBackup.zip, filename, 'application/zip');
  };

  $('#flashFirmware').onclick = () => {
    if (!activeFirmware) return;
    showFlashConfirm(
      activeFirmware,
      t('确认刷写 / 恢复应用固件', 'Confirm Flashing / Restoring Application Firmware'),
      t(
        '请确认已保存主控备份，且电台当前处于 PTT 升级模式（按住 PTT 开机，绿灯亮起后已松开 PTT）。\n传输期间请勿断电或拔线。',
        'Verify your controller backup is saved and the radio is in PTT upgrade mode (hold PTT at power-on, release when green LED lights).\nDo not power off or disconnect during flashing.'
      ),
      () => runMaintTask(async () => {
        const flasher = await acquireMaintenanceClient('ptt');
        await flasher.flash(activeFirmware.payload, setMaintProgress);
        notice(t(
          '固件刷写完成（246/246）。请关闭电台后正常开机验证启动。',
          'Firmware flashed (246/246). Power off and boot normally to verify startup.'
        ));
      })
    );
  };
}

function initMaintenanceInputs() {
  $('#dumperFile').onchange = async e => {
    const file = e.target.files[0]; e.target.value = '';
    if (!file) return;
    try {
      const bytes = new Uint8Array(await file.arrayBuffer());
      maintState.customDumper = parseApplicationImage(file.name, bytes, 'dumper');
      renderMaintenance();
      notice(t('已载入 Dumper：' + file.name + '（校验通过）', 'Loaded Dumper: ' + file.name + ' (verified)'));
    } catch (err) { notice(err.message, true); }
  };
  $('#firmwareFile').onchange = async e => {
    const file = e.target.files[0]; e.target.value = '';
    if (!file) return;
    try {
      const bytes = new Uint8Array(await file.arrayBuffer());
      maintState.customFirmware = parseApplicationImage(file.name, bytes, 'firmware');
      renderMaintenance();
      notice(t('已载入固件镜像：' + file.name + '（校验通过）', 'Loaded firmware image: ' + file.name + ' (verified)'));
    } catch (err) { notice(err.message, true); }
  };
  $('#spiRestoreFile').onchange = async e => {
    const file = e.target.files[0]; e.target.value = '';
    if (!file) return;
    try {
      check(file.size <= 64 * 1024 * 1024, t('文件过大', 'File is too large'));
      const raw = new Uint8Array(await file.arrayBuffer());
      const extracted = extractCodeplugFromSpiNor(raw);
      if (radio?.ready && radio.snapshot && !project.demo) {
        const base = radio.snapshot.slice();
        const target = extracted.subarray(0, base.length);
        const restored = new Project(base, false);
        restored.data.set(target);
        if (!same(sector(base, 0), sector(restored.data, 0))) restored.edits.set('settings', fields(restored.data, 'settings'));
        for (let i = 1; i <= CAPACITY; i++) {
          if (!same(record(base, i), record(restored.data, i))) {
            const f = fields(restored.data, i);
            restored.edits.set(i, f || {deleted: true});
          }
        }
        if (hasDirectory(base)) {
          const types = hasZones(base) ? ['C', 'G', 'Z'] : ['C', 'G'];
          for (const type of types) {
            for (let i = 1; i <= limits[type]; i++) {
              const k = type + i;
              if (!same(entryBytes(base, k), entryBytes(restored.data, k))) {
                const ent = entry(restored.data, k);
                restored.edits.set(k, ent || {deleted: true});
              }
            }
          }
        }
        show(restored);
        notice(t(
          '已从 spi-nor.bin 安全提取码表并与当前电台比对（共 ' + restored.sectors().length + ' 个变更扇区，未触碰校准与字库）。核对后可点击「写入电台」。',
          'Safely extracted codeplug from spi-nor.bin (' + restored.sectors().length + ' changed sector(s); calibration and fonts untouched). Review and click Write to Radio.'
        ));
      } else {
        show(new Project(extracted, false));
        notice(t(
          '已从 spi-nor.bin 提取码表（离线预览）。如需写回电台，请先连接并读取目标电台，再导入 spi-nor.bin 生成差异。',
          'Extracted codeplug from spi-nor.bin for offline preview. To write back, Connect & Read your radio first, then import spi-nor.bin.'
        ));
      }
    } catch (err) { notice(err.message, true); }
  };
}

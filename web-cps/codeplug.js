'use strict';
// One primary settings sector followed by 12 consecutive channel sectors.
const SECTOR = 4096, CAPACITY = 1024, SIZE = 13 * SECTOR, EXT = SECTOR - 128;
const view = b => new DataView(b.buffer, b.byteOffset, b.length);
const same = (a,b) => a.length === b.length && a.every((x,i) => x === b[i]);
const blank = a => a.every(x => x === 255);
const sector = (data,i) => data.subarray(i*SECTOR,(i+1)*SECTOR);
function check(ok,message) { if (!ok) throw Error(message); }

function crc16(bytes,n=65535) {
  for (const byte of bytes) {
    n ^= byte;
    for (let i=0; i<8; i++) n = (n>>>1) ^ (n&1 ? 0x8408 : 0);
  }
  return ~n & 65535;
}

const decoder = new TextDecoder('gbk');
let gbk;
function encodeName(name) {
  const bytes = [];
  for (const c of name) {
    if (/^[ -~]$/.test(c)) { bytes.push(c.charCodeAt(0)); continue; }
    if (!gbk) {
      gbk = new Map();
      for (let a=129; a<=254; a++) for (let b=64; b<=254; b++) {
        const ch = decoder.decode(Uint8Array.of(a,b));
        if (ch.length === 1 && ch !== '�' && !gbk.has(ch)) gbk.set(ch,[a,b]);
      }
    }
    check(gbk.has(c),t('名称含不支持的 GBK 字符','Name contains unsupported GBK characters'));
    bytes.push(...gbk.get(c));
  }
  check(bytes.length<=16,t('名称最多 16 字节，一个汉字占两字节','Name must be at most 16 bytes (2 bytes per Chinese character)'));
  return bytes;
}

function integer(s,min,max) {
  check(/^\d+$/.test(s) && +s>=min && +s<=max,t('请输入 '+min+' 至 '+max+' 的整数','Enter an integer between '+min+' and '+max));
  return +s;
}
function frequency(s) {
  const n = Math.round(+s*100000);
  check(/^\d{3}(\.\d{1,5})?$/.test(s) &&
    ((n>=13600000 && n<=17400000) || (n>=40000000 && n<=48000000)),
    t('频率应在 136–174 或 400–480 MHz 内，最多五位小数','Frequency must be within 136–174 or 400–480 MHz (up to 5 decimals)'));
  return n;
}
function tone(s) {
  if (!s) return 0;
  if (/^D[0-7]{3}[NI]$/.test(s) && s.slice(1,4)!=='000')
    return (s.endsWith('I') ? 0x3000 : 0x2000) | parseInt(s.slice(1,4),8);
  check(/^\d{2,3}(\.\d)?$/.test(s) && +s>=60 && +s<=260,t('亚音请留空或填写 60.0–260.0、D023N、D023I 等','Leave tone blank or enter 60.0–260.0, D023N, or D023I'));
  return 0x1000 | Math.round(+s*10);
}
function toneText(n) {
  const v = n & 4095;
  return ['', (v/10).toFixed(1), 'D'+v.toString(8).padStart(3,'0')+'N',
    'D'+v.toString(8).padStart(3,'0')+'I'][n>>12] ?? '?';
}

function record(bytes,slot) {
  integer(slot,1,CAPACITY);
  const start = SECTOR+(slot-1)*48;
  return bytes.subarray(start,start+48);
}
// Reserved stock mode 2. Older main firmware rejects it before selecting RF.
const editableModes=['FM','DMR','YSF'];
const ysfTag=Uint8Array.of(89,83,70,1);
function ysfPair(rx,tx) {
  return (rx>=13600000 && rx<=17400000 && tx>=13600000 && tx<=17400000) ||
         (rx>=40000000 && rx<=48000000 && tx>=40000000 && tx<=48000000);
}
function readYsf(r,d) {
  const call=String.fromCharCode(...r.subarray(19,29));
  if ((r[0]&0x2f) || r[1] || (r[3]&127) || r[4] || r[29] ||
      !same(r.subarray(13,17),ysfTag) || d.getUint16(30,true)!==crc16(r.subarray(0,30)) ||
      r[17]>99 || r[18]>99 || !ysfPair(d.getUint32(5,true),d.getUint32(9,true)) ||
      !/^[A-Z0-9/-]* *$/.test(call) || (!(r[0]&16) && !call.trim())) return null;
  return {ysfCall:call.trimEnd(),rxDgid:String(r[17]),txDgid:String(r[18])};
}
function writeYsf(r,d,p) {
  const call=(p.ysfCall||'').trim();
  check(ysfPair(frequency(p.rx),frequency(p.tx)),t('YSF 收发频率必须在同一频段','YSF RX and TX must be in the same band'));
  check(/^[A-Za-z0-9/-]{0,10}$/.test(call) && (p.listen==='1'||call),
    t('YSF 发射需要本机呼号，最多 10 位字母、数字、/ 或 -','Enter a YSF callsign for TX (up to 10 letters, digits, / or -)'));
  r[0]=128|(integer(p.listen,0,1)<<4);
  r[3]&=128;
  r.set(ysfTag,13);
  r[17]=integer(p.rxDgid,0,99);
  r[18]=integer(p.txDgid,0,99);
  r.set(new TextEncoder().encode(call.toUpperCase().padEnd(10)),19);
  d.setUint16(30,crc16(r.subarray(0,30)),true);
}
function channel(r) {
  if (blank(r)) return null;
  const d=view(r), analog=(r[0]>>6)===1;
  // Match stock_channel_decode: byte 4 bits 4..5 select analog modulation.
  const ysf=(r[0]>>6)===2;
  const mode=ysf?'YSF':analog?['FM','AM','SSB'][(r[4]>>4)&3]:'DMR';
  if (!ysf && (!mode || r[0]>=128 || (r[0]&48)>16 || (analog ? r[4]&8 : d.getUint16(20,true)))) return {mode:'锁定'};
  const end = r.findIndex((x,i)=>i>=32 && (x===0 || x===255));
  const fields = {
    mode, name:decoder.decode(r.slice(32,end<0?48:end)),
    rx:(d.getUint32(5,true)/100000).toFixed(5), tx:(d.getUint32(9,true)/100000).toFixed(5),
    power:(r[2]>>6)===1?'1':'0', txTimeout:String(r[2]&63), listen:String((r[0]>>4)&1), skip:String(r[3]>>7)
  };
  if (ysf) {
    const config=readYsf(r,d);
    return config?Object.assign(fields,config):{mode:'锁定'};
  }
  if (analog && mode!=='FM') return fields;
  return Object.assign(fields,analog ? {
    narrow:(r[4]>>6)===1?'1':'0', rt:toneText(d.getUint16(13,true)), tt:toneText(d.getUint16(15,true))
  } : {
    slot:String(1+((r[0]>>1)&1)), color:String(r[1]>>4), contact:String(d.getUint16(17,true)+1),
    group:String(r[19]), id:r[0]&8 ? d.getUint32(22,true).toString(16) : ''
  });
}
function setChannel(r,p) {
  const old = channel(r);
  const converting=old && old.mode!==p.mode;
  check(old?.mode!=='锁定' && ((old && old.mode===p.mode) || editableModes.includes(p.mode)),t('不支持该信道类型','Unsupported channel mode'));
  if (converting) {
    // Remove stale slot, ID override, colour, signaling, tones, contact and
    // encryption. Keep the raw timeout/power byte, scan flag and common data.
    frequency(p.rx);
    frequency(p.tx);
    r[0]=(p.mode==='FM'?64:0)|(r[0]&0x30);
    r[1]=0;
    const admit=(r[3]>>(old.mode==='DMR'?5:3))&3;
    r[3]=(r[3]&0x87)|(admit<<(p.mode==='DMR'?5:3));
    r[4]=0;
    r.fill(0,13,old.mode==='YSF'||p.mode==='YSF'?32:26);
  } else if (!old) {
    r.fill(0);
    r[0] = p.mode==='FM'?64:0;
    r[2] = 6; // 60 s timeout
    r.fill(255,32);
  }
  const d = view(r), changed = k => old?.[k]!==p[k];
  function bits(index,mask,value) { r[index] = (r[index]&~mask) | value; }
  if (changed('name')) {
    r.fill(255,32);
    r.set(encodeName(p.name),32);
  }
  if (changed('rx')) d.setUint32(5,frequency(p.rx),true);
  if (changed('tx')) d.setUint32(9,frequency(p.tx),true);
  if (changed('listen')) bits(0,48,integer(p.listen,0,1)<<4);
  if (changed('skip')) bits(3,128,integer(p.skip,0,1)<<7);
  if (p.txTimeout!==undefined && changed('txTimeout')) bits(2,63,integer(p.txTimeout,0,63));
  if (changed('power')) bits(2,192,integer(p.power,0,1)<<6);
  if (p.mode==='YSF') {
    writeYsf(r,d,p);
  } else if (p.mode==='FM') {
    if (changed('narrow')) bits(4,192,integer(p.narrow,0,1)<<6);
    if (changed('rt')) d.setUint16(13,tone(p.rt),true);
    if (changed('tt')) d.setUint16(15,tone(p.tt),true);
  } else if (p.mode==='DMR') {
    if (changed('slot')) bits(0,2,(integer(p.slot,1,2)-1)<<1);
    if (changed('color')) bits(1,240,integer(p.color,0,15)<<4);
    if (changed('contact')) d.setUint16(17,integer(p.contact,1,10000)-1,true);
    if (changed('group')) r[19]=integer(p.group,0,255);
    if (changed('id')) {
      bits(0,8,p.id?8:0);
      if (p.id) d.setUint32(22,parseInt(integer(p.id,1,16776415).toString(),16),true);
    }
  }
}

const packetFields = {call:[8,10],target:[18,10],position:[28,20],text:[48,68]};
function validatePacket(p) {
  check(/^[0-9A-F]{4}$/.test(p.mdc),t('MDC ID 应为四位十六进制数','MDC ID must be 4 hexadecimal digits'));
  for (const s of [p.call,p.target])
    check(!s || /^[A-Z0-9]{1,6}(-([1-9]|1[0-5]))?$/.test(s),t('呼号限 1–6 位大写字母或数字，可加 -1 至 -15','Callsign must be 1–6 uppercase letters/digits with optional -1 to -15'));
  const pos = p.position;
  check(!pos || (/^\d{2}[0-5]\d\.\d\d[NS][/\\A-Z0-9]\d{3}[0-5]\d\.\d\d[EW][!-~]$/.test(pos)
    && +pos.slice(0,7)<=9000 && +pos.slice(9,17)<=18000),t('位置格式或范围错误，例如 3112.00N/12130.00E-','Invalid position format or range, e.g. 3112.00N/12130.00E-'));
  check(/^[ -~]{0,67}$/.test(p.text) && !/[{|~]/.test(p.text),t('短信限 67 个可打印 ASCII 字符，不含 { | ~','Message must be up to 67 printable ASCII characters without { | ~'));
}
function packet(b) {
  if (blank(b)) return {mdc:'0000',call:'',target:'',position:'',text:''};
  if (!same(b.slice(0,5),Uint8Array.of(85,86,52,88,1)) || b[5]!==255 || !blank(b.slice(116,126)) ||
      view(b).getUint16(126,true)!==crc16(b.slice(0,126))) return null;
  const p = {mdc:view(b).getUint16(6,true).toString(16).toUpperCase().padStart(4,'0')};
  for (const [key,[offset,size]] of Object.entries(packetFields)) {
    const field = b.slice(offset,offset+size), end = field.indexOf(0);
    if (end<0) return null;
    p[key]=String.fromCharCode(...field.slice(0,end));
  }
  try { validatePacket(p); return p; } catch { return null; }
}
function setPacket(b,p) {
  validatePacket(p);
  b.set([85,86,52,88,1]);
  view(b).setUint16(6,parseInt(p.mdc,16),true);
  for (const [key,[offset,size]] of Object.entries(packetFields)) {
    b.fill(0,offset,offset+size);
    b.set(new TextEncoder().encode(p[key]),offset);
  }
  view(b).setUint16(126,crc16(b.slice(0,126)),true);
}

// UV4M v1, one bit per memory slot. Keep the stock channel bytes intact.
const MDC_OFFSET=EXT-136, MDC_HEADER=Uint8Array.of(85,86,52,77,1,255);
function mdcMap(data) {
  const b=data.subarray(MDC_OFFSET,EXT);
  if (blank(b)) return new Uint8Array(128);
  if (!same(b.subarray(0,6),MDC_HEADER) || view(b).getUint16(134,true)!==crc16(b.subarray(0,134))) return null;
  return b.slice(6,134);
}
// UV4D holds the two optional AX.25 hops. UV4A stores mode+1, zero uses UV4M.
const PATH_OFFSET=0x400, MODES_OFFSET=0x420, MODE_LOG=MODES_OFFSET+520;
function pathFields(data) {
  const b=data.subarray(PATH_OFFSET,MODES_OFFSET);
  if (blank(b)) return {via1:'',via2:''};
  if (!same(b.subarray(0,6),Uint8Array.of(85,86,52,68,1,255)) || !blank(b.subarray(26,30)) ||
      crc16(b.subarray(0,30))!==view(b).getUint16(30,true)) return null;
  const via={};
  for (const [key,i] of [['via1',6],['via2',16]]) {
    const part=b.slice(i,i+10), end=part.indexOf(0);
    if (end<0) return null;
    via[key]=String.fromCharCode(...part.slice(0,end));
  }
  try { validatePath(via); return via; } catch { return null; }
}
function validatePath({via1,via2}) {
  check(!via2 || via1,t('请先填写第一跳','Fill in hop 1 before hop 2'));
  for (const hop of [via1,via2]) check(!hop || /^[A-Z0-9]{1,6}(-([1-9]|1[0-5]))?$/.test(hop),t('转发路径每跳填写一个呼号及可选 SSID','Each path hop must be a callsign with optional SSID'));
}
function setPath(data,p) {
  validatePath(p);
  const b=data.subarray(PATH_OFFSET,MODES_OFFSET);
  b.set([85,86,52,68,1,255]);
  b.fill(0,6,26);
  b.set(new TextEncoder().encode(p.via1),6);
  b.set(new TextEncoder().encode(p.via2),16);
  view(b).setUint16(30,crc16(b.subarray(0,30)),true);
}
function channelModes(data) {
  const b=data.subarray(MODES_OFFSET,MODE_LOG), modes=new Uint8Array(CAPACITY);
  if (!blank(b)) {
    if (!same(b.subarray(0,6),Uint8Array.of(85,86,52,65,1,255)) ||
        view(b).getUint16(518,true)!==crc16(b.subarray(0,518))) return null;
    for (let i=0;i<CAPACITY;i++) {
      modes[i]=(b[6+(i>>1)]>>(4*(i&1)))&15;
      if (modes[i]>5) return null;
    }
  }
  const d=view(data);
  for (let i=MODE_LOG;i<POWER_OFFSET;i+=4) {
    if (d.getUint32(i,true)===0xffffffff) return blank(data.subarray(i,POWER_OFFSET))?modes:null;
    const word=d.getUint16(i,true), mode=(word>>10)&7;
    if ((word&0xe000)!==0xa000 || mode>4 || d.getUint16(i+2,true)!==crc16(data.subarray(i,i+2))) return null;
    modes[word&1023]=mode+1;
  }
  return modes;
}
function signalMode(bits,modes,index) {
  if (modes?.[index]) return modes[index]-1;
  return bits?(bits[index>>3]>>(index&7))&1:0;
}
function applyMap(data,base,edits) {
  const bits=mdcMap(base), modes=channelModes(base);
  if (!bits || !modes) return;
  let changed=false;
  for (const [key,p] of edits) {
    if (typeof key!=='number') continue;
    const leavingAnalog=p.mode!=='FM' && (record(base,key)[0]>>6)===1;
    if (p.mode!=='FM' && !leavingAnalog) continue;
    const i=key-1, mode=leavingAnalog?0:p.mdcEnabled==='1'?1:Number(p.aprs||0);
    if (mode===signalMode(bits,modes,i)) continue;
    changed=true;
    if (mode===1) bits[i>>3]|=1<<(i&7);
    else bits[i>>3]&=~(1<<(i&7));
    modes[i]=mode>=2?mode+1:0;
  }
  if (!changed) {
    data.set(base.subarray(MODES_OFFSET,POWER_OFFSET),MODES_OFFSET);
    data.set(base.subarray(MDC_OFFSET,EXT),MDC_OFFSET);
    return;
  }
  const b=data.subarray(MDC_OFFSET,EXT);
  if (bits.some(Boolean) || !blank(base.subarray(MDC_OFFSET,EXT))) {
    b.set(MDC_HEADER);
    b.set(bits,6);
    view(b).setUint16(134,crc16(b.subarray(0,134)),true);
  } else b.fill(255);
  const a=data.subarray(MODES_OFFSET,POWER_OFFSET);
  a.fill(255);
  if (modes.some(Boolean)) {
    a.set([85,86,52,65,1,255]);
    for (let i=0;i<CAPACITY;i+=2) a[6+(i>>1)]=modes[i]|(modes[i+1]<<4);
    view(a).setUint16(518,crc16(a.subarray(0,518)),true);
  }
}

// UV4P v1. 0 inherits the stock bit, 1..3 are fixed, 4 follows user power.
// The panel appends checksummed edits. CPS folds these into the map on power changes.
const POWER_OFFSET=0x800, POWER_LOG=POWER_OFFSET+520;
const POWER_LOG_CAPACITY=(MDC_OFFSET-POWER_LOG)/4;
const POWER_HEADER=Uint8Array.of(85,86,52,80,1);
function powerMap(data) {
  const b=data.subarray(POWER_OFFSET,POWER_LOG);
  const levels=new Uint8Array(CAPACITY);
  let user=0;
  if (!blank(b)) {
    if (!same(b.subarray(0,5),POWER_HEADER) || b[5]>2 ||
        view(b).getUint16(518,true)!==crc16(b.subarray(0,518))) return null;
    user=b[5];
    for (let i=0;i<CAPACITY;i++) {
      levels[i]=(b[6+(i>>1)]>>(4*(i&1)))&15;
      if (levels[i]>4) return null;
    }
  }
  let at=POWER_LOG;
  const d=view(data);
  for (;at<MDC_OFFSET;at+=4) {
    if (d.getUint32(at,true)===0xffffffff) {
      if (!blank(data.subarray(at,MDC_OFFSET))) return null;
      break;
    }
    const word=d.getUint16(at,true), level=(word>>10)&3;
    if (d.getUint16(at+2,true)!==crc16(data.subarray(at,at+2))) return null;
    if (word>=0xc000 && word<=0xc002) {
      user=word-0xc000;
      continue;
    }
    if ((word&0xe000)!==0xa000 || level>2) return null;
    const follow=word&0x1000;
    levels[word&1023]=follow?4:level+1;
    if (follow) user=level;
  }
  return {levels,user,remaining:(MDC_OFFSET-at)/4};
}
function setPowers(data,{levels,user}) {
  const b=data.subarray(POWER_OFFSET,MDC_OFFSET);
  b.fill(255);
  b.set(POWER_HEADER);
  b[5]=user;
  for (let i=0;i<CAPACITY;i+=2) b[6+(i>>1)]=levels[i]|(levels[i+1]<<4);
  view(b).setUint16(518,crc16(b.subarray(0,518)),true);
}
// Byte offsets in the stock primary settings sector. Only overwrite a field
// explicitly changed by the user, including when importing an older project.
const deviceBytes={
  autoLock:[0x5f,63], backlight:[0x60,1], light:[0x61,4], lightTime:[0x62,63],
  contrast:[0xe9,50], sql:[0x102,10], fmMic:[0x105,31], fmSpeaker:[0x106,63],
  glitch:[0x114,10], dmrSql:[0x193,16]
};
function fields(data,key,map,powers=powerMap(data),modes=channelModes(data)) {
  if (key==='packet') {
    const p=packet(data.subarray(EXT,SECTOR));
    return p && Object.assign(p,pathFields(data));
  }
  if (key==='settings') {
    const values={dmr:view(data).getUint32(0x180,true).toString(16)};
    for (const [name,[offset]] of Object.entries(deviceBytes)) values[name]=String(data[offset]);
    if (powers) {
      values.userPower=String(powers.user);
      if (powers.remaining<POWER_LOG_CAPACITY) values.compactPower='0';
    }
    return values;
  }
  const c=channel(record(data,key));
  if (c && c.mode!=='锁定' && powers?.levels[key-1]) c.power=String(powers.levels[key-1]-1);
  if (c?.mode==='FM') {
    if (map===undefined) map=mdcMap(data);
    if (map && modes) {
      const mode=signalMode(map,modes,key-1);
      c.mdcEnabled=mode===1?'1':'0';
      c.aprs=mode>=2?String(mode):'0';
    }
  }
  return c;
}
function update(data,key,p) {
  check(p && Object.values(p).every(x=>typeof x==='string'),t('无效配置','Invalid configuration'));
  const old = fields(data,key);
  if (key==='packet') {
    check(old && ['mdc',...Object.keys(packetFields)].every(k=>Object.hasOwn(p,k)),t('扩展区受保护','Extension region is protected'));
    if ('via1' in p || 'via2' in p) {
      check('via1' in old && 'via1' in p && 'via2' in p,t('路径区受保护','Path region is protected'));
      if (p.via1!==old.via1 || p.via2!==old.via2) setPath(data,p);
    }
    if (['mdc',...Object.keys(packetFields)].some(k=>old[k]!==p[k])) setPacket(data.subarray(EXT,SECTOR),p);
  } else if (key==='settings') {
    if (p.userPower!==undefined && p.userPower!==old.userPower) {
      const powers=powerMap(data);
      check(powers,t('功率扩展区受保护','Power extension region is protected'));
      powers.user=integer(p.userPower,0,2);
      setPowers(data,powers);
    }
    if (p.dmr!==old.dmr) view(data).setUint32(0x180,parseInt(integer(p.dmr,1,16776415).toString(),16),true);
    for (const [name,[offset,max]] of Object.entries(deviceBytes)) {
      if (name in p && p[name]!==old[name]) data[offset]=integer(p[name],0,max);
    }
  } else {
    if (old && old.mode!==p.mode) {
      check(mdcMap(data) && channelModes(data),t('信道数据扩展区受保护，不能转换制式','Channel data extension is protected; cannot switch mode'));
      if (p.mode==='DMR') {
        check(p.contact,t('请选择发射联系人或通话组','Select a TX contact or talkgroup'));
      }
      if (p.mode!=='FM') applyMap(data,data,[[key,p]]);
    }
    if ('mdcEnabled' in p || 'aprs' in p) {
      const aprs=p.aprs??'0', mdcEnabled=p.mdcEnabled??'0';
      check(p.mode==='FM' && ['0','1'].includes(mdcEnabled) && ['0','2','3','4'].includes(aprs) &&
        (mdcEnabled==='0'||aprs==='0') && mdcMap(data) && channelModes(data),t('信道数据模式无效或受保护','Channel data mode is invalid or protected'));
      applyMap(data,data,[[key,{...p,mdcEnabled,aprs}]]);
    }
    const level=integer(p.power,0,3);
    const stock=channel(record(data,key));
    const changed=p.power!==old?.power;
    if (changed) {
      const powers=powerMap(data);
      check(powers || level<2,t('功率扩展区受保护','Power extension region is protected'));
      if (powers && (level>=2 || powers.levels[key-1])) {
        powers.levels[key-1]=level>=2?level+1:0;
        setPowers(data,powers);
      }
    }
    // Do not rewrite a stock power bit for an unrelated edit or an extended mode.
    const power=changed && level<2?p.power:(stock?.power??'0');
    setChannel(record(data,key),{...p,power});
  }
}

function packetIssue(c,profile) {
  if (!['2','3'].includes(c?.aprs)) return '';
  if (c.listen==='1') return t('只收信道不能发包，请改为 APRS 仅接收或启用收发','RX-only channel cannot transmit packets; switch to APRS RX-only or enable TX');
  if (!profile || !('via1' in profile)) return t('数据参数或路径区受保护','Packet profile or path region is protected');
  if (!profile.call) return t('缺少本机呼号','Missing local callsign');
  if (c.aprs==='2' && !profile.position) return t('缺少固定位置','Missing fixed position');
  if (c.aprs==='3' && (!profile.target || !profile.text.trim())) return t('缺少目标呼号或短信内容','Missing target callsign or message text');
  return '';
}
function checkPackets(project) {
  const data=project.data, map=mdcMap(data), modes=channelModes(data), profile=fields(data,'packet');
  if (!modes) return;
  for (let i=0;i<CAPACITY;i++) {
    if (modes[i]!==3 && modes[i]!==4) continue;
    const issue=packetIssue(fields(data,i+1,map,null,modes),profile);
    check(!issue,t('信道 '+(i+1)+' · '+issue,'Channel '+(i+1)+' · '+issue));
  }
}
// A layout contains only original slot numbers, never imported raw writes.
// Rebuild from the radio snapshot to retain every opaque byte of moved records.
function reorderBase(base,origins) {
  if (!origins.size) return base;
  const data=base.slice(), power=powerMap(base), modes=channelModes(base), bits=mdcMap(base);
  check(power && modes && bits,t('信道扩展区受保护，不能移动或删除','Channel extension region is protected; cannot move or delete'));
  const levels=power.levels.slice(), signals=new Map(), used=new Set();
  for (const [i,j] of origins) {
    check(Number.isInteger(i)&&i>=1&&i<=CAPACITY&&Number.isInteger(j)&&j>=0&&j<=CAPACITY,t('无效槽号','Invalid slot number'));
    check(channel(record(base,i))?.mode!=='锁定',t('锁定的信道不能移动或删除','Locked channel cannot be moved or deleted'));
  }
  for (let i=1;i<=CAPACITY;i++) {
    const j=origins.get(i)??i;
    check(!j || !used.has(j),t('信道来源重复','Duplicate channel source'));
    if (j) used.add(j);
    if (i===j) continue;
    const dest=record(data,i);
    if (j) dest.set(record(base,j)); else dest.fill(255);
    levels[i-1]=j?power.levels[j-1]:0;
    const mode=j && channel(dest)?.mode==='FM'?signalMode(bits,modes,j-1):0;
    signals.set(i,{mode:'FM',mdcEnabled:mode===1?'1':'0',aprs:mode>=2?String(mode):'0'});
  }
  if (!same(levels,power.levels)) setPowers(data,{levels,user:power.user});
  applyMap(data,base,signals);
  return data;
}
class Project {
  constructor(base,demo=false,origins=new Map()) {
    check([SIZE,FULL_SIZE,ZONE_SIZE].includes(base.length) && [0xabcd,0x1111,0x2222].includes(view(base).getUint16(12,true)),
      t('主设置区无效或版本不兼容','Primary settings sector is invalid or incompatible'));
    this.base=base;
    this.demo=demo;
    this.origins=origins;
    this.layout=reorderBase(base,origins);
    this.data=this.layout.slice();
    this.changes=new Map();
    this.edits=new Map();
    this.originalPower=powerMap(this.layout);
    this.powerLevels=this.originalPower?.levels.slice();
    for (const key of origins.keys()) this.sync(key);
  }
  fork() {
    return Object.assign(Object.create(Project.prototype),this,{
      data:this.data.slice(), powerLevels:this.powerLevels?.slice(),
      changes:new Map(this.changes), edits:new Map(this.edits)
    });
  }
  save(key,p) {
    if (isDirectory(key)) {
      const r=entryBytes(this.data,key), original=entryBytes(this.base,key);
      const tmp=original.slice();
      if (p) putEntry(this.base,key,p,tmp);
      r.set(tmp);
      if (same(r,original)) this.changes.delete(key);
      else this.changes.set(key,entry(this.data,key)||{deleted:true});
      this.sync(key);
      return;
    }
    check(['settings','packet'].includes(key) || (Number.isInteger(key)&&key>=1&&key<=1024),t('无效信道号','Invalid channel number'));
    const next=this.layout.slice();
    if (p) update(next,key,p);
    const source=fields(next,key);
    if (key==='settings' && p?.compactPower==='1' && this.originalPower?.remaining<POWER_LOG_CAPACITY)
      source.compactPower='1';
    if (JSON.stringify(source)===JSON.stringify(fields(this.layout,key))) this.changes.delete(key);
    else this.changes.set(key,source);
    if (typeof key==='number') {
      record(this.data,key).set(record(next,key));
    } else {
      // Settings, packet identity and channel flags share one sector.
      this.data.set(sector(this.layout,0));
      for (const k of ['settings','packet']) if (this.changes.has(k)) update(this.data,k,this.changes.get(k));
    }
    applyMap(this.data,this.layout,this.changes);
    if (this.originalPower) {
      if (typeof key==='number') this.powerLevels[key-1]=powerMap(next).levels[key-1];
      const user=Number(this.changes.get('settings')?.userPower??this.originalPower.user);
      const compact=this.changes.get('settings')?.compactPower==='1';
      if (!compact && user===this.originalPower.user && same(this.powerLevels,this.originalPower.levels))
        this.data.set(this.layout.subarray(POWER_OFFSET,MDC_OFFSET),POWER_OFFSET);
      else setPowers(this.data,{levels:this.powerLevels,user});
    }
    this.sync(key);
  }
  sync(key) {
    if (this.changes.has(key)) this.edits.set(key,this.changes.get(key));
    else if (this.origins.has(key)) this.edits.set(key,fields(this.layout,key)||{deleted:true});
    else this.edits.delete(key);
  }
  // Return a new project so a two-slot operation is atomic and undoable.
  rearrange(from,to=0) {
    const origins=new Map(this.origins), edits=new Map(this.changes);
    for (const i of to?[from,to]:[from]) {
      const c=channel(record(this.data,i));
      check(c && c.mode!=='锁定',t('请选择可编辑的信道','Select an editable channel'));
    }
    const assign=(i,j)=>{
      const source=j?(this.origins.get(j)??j):0;
      if (source===i || (!source && blank(record(this.base,i)))) origins.delete(i);
      else origins.set(i,source);
      if (j && this.changes.has(j)) edits.set(i,this.changes.get(j));
      else edits.delete(i);
    };
    assign(from,to);
    if (to) assign(to,from);
    const next=new Project(this.base,this.demo,origins);
    for (const [key,value] of edits) next.save(key,value);
    return next;
  }
  withDirectory(snapshot) {
    if (!snapshot || snapshot.length<=this.base.length || ![FULL_SIZE,ZONE_SIZE].includes(snapshot.length) ||
        !same(this.base,snapshot.subarray(0,this.base.length))) return this;
    const next=new Project(snapshot,this.demo,this.origins);
    for (const [k,p] of this.changes) next.save(k,p);
    return next;
  }
  sectors() {
    return Array.from({length:this.base.length/SECTOR},(_,i)=>i).filter(i=>!same(sector(this.base,i),sector(this.data,i)));
  }
  export() {
    let encoded='';
    for (let i=0;i<this.base.length;i+=16384) encoded+=String.fromCharCode(...this.base.subarray(i,i+16384));
    const format=this.base.length===ZONE_SIZE?'UV4R-CPS-3':(this.origins.size||this.base.length===FULL_SIZE?'UV4R-CPS-2':'UV4R-CPS-1');
    return JSON.stringify({format,
      demo:this.demo,origins:[...this.origins],
      base:btoa(encoded),crc:crc16(this.base),edits:[...this.changes]});
  }
  static open(text) {
    const obj=JSON.parse(text);
    check(['UV4R-CPS-1','UV4R-CPS-2','UV4R-CPS-3'].includes(obj.format) && obj.base.length<700000 && obj.edits.length<=12000,t('项目格式错误','Invalid project format'));
    const base=Uint8Array.from(atob(obj.base),c=>c.charCodeAt(0));
    check(obj.crc===crc16(base),t('项目校验失败','Project checksum mismatch'));
    const project=new Project(base,obj.demo===true,new Map(obj.origins||[]));
    for (const [key,p] of obj.edits) project.save(key,p);
    return project;
  }
}

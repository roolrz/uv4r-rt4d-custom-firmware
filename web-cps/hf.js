'use strict';
// FM100B .32 physical update region. Never use AT32 addresses or PTT commands here.
const HF = (() => {
  const first=0x11000, last=0x185000, sector=4096, size=last-first+sector;
  const bankStart=0x187000, bankSize=8*sector;
  const bankPages=Array.from({length:8},(_,i)=>bankStart+i*sector);
  const bankCRC=0x1bce58f2, blankCRC=0x0eab98f5;
  const bankHash='1d85fd25443c6b308db74f37a0e9bb7544dc54db1bbe679050463d1794ffe317';
  const endpoints=[last,first];
  // Only the XOR mask is sparse. Program every sector in the application,
  // leaving the reset entry and RBL metadata until the body is complete.
  const deltaSectors=[...Array.from({length:157},(_,i)=>0x28000+i*sector),first,last];
  const syncSectors=[0x36000, 0x51000, 0x56000, 0x5e000, 0x62000, 0xa1000, 0x185000];
  const ysfSectors=[0x2d000, 0x36000, 0x38000, 0x42000, 0x43000, 0x44000, 0x55000, 0x56000,
                    0x57000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000];
  const driveSectors=[0x2d000, 0x36000, 0x38000, 0x42000, 0x43000, 0x44000, 0x4d000, 0x4e000, 0x4f000,
                      0x56000, 0x57000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000];
  const reducedSectors=[0x2d000, 0x36000, 0x38000, 0x42000, 0x43000, 0x56000, 0x57000,
                        0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000];
  const update=[...Array.from({length:size/sector-2},(_,i)=>first+(i+1)*sector),first,last];
  const extraSectors={
    multi:[0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x42000, 0x43000, 0x44000, 0x48000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000],
    audio:[0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x42000, 0x43000, 0x44000, 0x48000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x7d000, 0x185000],

    digital:[0x2d000, 0x33000, 0x34000, 0x36000, 0x38000, 0x40000, 0x42000, 0x43000, 0x44000, 0x48000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x7b000, 0x7c000, 0x185000],
    conventional:[0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x41000, 0x42000, 0x43000, 0x44000, 0x48000, 0x49000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x59000, 0x5b000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x79000, 0x7b000, 0x7c000, 0x7d000, 0x185000],
    dstar:[0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x41000, 0x42000, 0x43000, 0x44000, 0x48000, 0x49000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5b000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x79000, 0x7b000, 0x7c000, 0x7d000, 0x185000],
    m17:[0x2d000, 0x2e000, 0x33000, 0x34000, 0x36000, 0x38000, 0x39000, 0x3a000, 0x40000, 0x41000, 0x42000, 0x43000, 0x44000, 0x48000, 0x49000, 0x4d000, 0x4e000, 0x4f000, 0x55000, 0x56000, 0x57000, 0x5b000, 0x5c000, 0x5d000, 0x5e000, 0x62000, 0x77000, 0x79000, 0x7b000, 0x7c000, 0x7d000, 0x185000],
  };
  const profiles={
    multi:['2.1.0.0',0xf960fcf8,'4eb97550611fdec07a11a1f8bd183ef46ecc66e3c79e860efca4030b7fa5dea7'],
    readerMulti:['Reader / 2.1.0.0',0xd89233a8,'c6830f49c272a843fce57355d079c8c7eb68b1a207698a59ac589ee69a00e43b'],
    audio:['2.0.1.16',0xcd094946,'7017190af07e62876a171dc53a4e13df4b0a20292c5e472a0ed0df02062eb15f'],
    readerAudio:['Reader / 2.0.1.16',0x0c07b6c1,'865d8bd133e025e99202d4d8bbe528e2e8567c24a16561c0f1dbd49e99967af9'],
    digital:['2.0.1.10',0xcff636f3,'069c578367c3191fcdd02892740e11705715ff2819eaeb5ffe3c0f2a353fb0e5'],
    readerDigital:['Reader / 2.0.1.10',0xeacbdeea,'2cfee8ae0ed5908ef0290670bb317199f6bef775658d3ee322eda3342b075167'],
    conventional:['2.0.1.11',0x6ecf28e2,'097c4e7b9da7c5789c507d9c6ea8830815ee29ae36a6e013cc1437c5516cffbb'],
    readerConventional:['Reader / 2.0.1.11',0x83ea2bee,'cc8f5a4dcd9a13a4435d9365599c8f9fef386a479b0b8b8f564ce62c685bb182'],
    dstar:['2.0.1.12',0x64d76e79,'7f2db1284956be7fabf54ae11a0b13da2d2294395b275421514b3216db313fd8'],
    readerDstar:['Reader / 2.0.1.12',0xeb5cacbc,'8e8545bbd21e14813a1cab115c60e96a659be8a18073223d2141af4b149a1176'],
    m17:['2.0.1.13',0x7ebaaf6d,'17eb0ff31b186bfce01e69f3d4e4a04bb830cc0abb7b50471e303b695e907681'],
    readerM17:['Reader / 2.0.1.13',0x8b125e47,'b84c42a0baea1432ce45f2723c67e36ffa0b46eedba0822a00aec6c229993bee'],
    stock:['1.2.0.32',0x0294a822,'f8f84eaf8779fad28914204d75732bb48390aec57679a91f61129420d75d7c01'],
    v2:['2.0.0.0',0x30f52eb6,'1f1b9a4276d89e4fef40e0227bd733e1a6ea559a4fc6a4bc5591a4d686256072'],
    sync:['2.0.0.4',0x2b41a16d,'a5f3616fb08fd7a640c6b36a2d163014c751539ca66624325f12496921593f1e'],
    reduced:['2.0.1.7',0x5838d486,'591502249a51e292eff8985dc74133b5f17c937244bc26662d1f402acdf36e8d'],
    readerReduced:['Reader / 2.0.1.7',0xc49b8a38,'996ba3543f4b49fa5ecdffd8b0d40558aad02f8ec10be62542614da88197801b'],
    drive:['2.0.1.6',0x67780608,'9a7f05493225fb4b2671fd9c801b90caf16b7c1b32babcdfdb15a3ea732766b4'],
    readerDrive:['Reader / 2.0.1.6',0x47d6b0fd,'a0496ae12c84f4878c368fe47ca4f509f16011cd827a10a5a438118653177aa2'],
    dn:['2.0.1.5',0xdaf5ab4b,'77afa0b40b669b9010230cf146b2062904988ba3d2ee157f78120df459108939'],
    readerDn:['Reader / 2.0.1.5',0x9912ae95,'b91d145a1f4ae180142d248a9837cbb47b1df340932a6f3ca70286827952bdf7'],
    ysf:['2.0.1.4',0x8bdc9bb2,'06c95d218a68499bc7f98825f8632fe27b29137360fcbc27c9e29a48530ea916'],
    readerYsf:['Reader / 2.0.1.4',0x5a4faca0,'441e8637405bd6abda372e2978a3931382f24c5646292bd13730d2b473063cf3'],
    readerSync:['Reader / 2.0.0.4',0xea3859da,'1f6acca8fecc6527a72af428b0018c25aeee45c6ebc353623cfd05b722a9ecfc'],
    reader:['Reader / 1.2.0.32',0x5624a14a,'4d2166e569187bbdc41dd3f35fa34101abe8fb1190bd18c10ad6da157ed0bfee'],
    reader2:['Reader / 2.0.0.0',0xd368a3e4,'9c0b36e1d62c6cc1606214df235aaa5b72da9a872f1e171ac24e8719c2710faa']
  };
  const original={readerMulti:'multi',readerAudio:'audio',reader:'stock',reader2:'v2',readerSync:'sync',readerYsf:'ysf',readerDn:'dn',readerDrive:'drive',readerReduced:'reduced',
    readerDigital:'digital',readerConventional:'conventional',readerDstar:'dstar',readerM17:'m17'};
  const latest='multi';
  const upgrades=Object.freeze([latest,'reduced']);
  const deviceCRC=data=>(~crc32(data))>>>0;
  const name=id=>profiles[id][0], digest=id=>profiles[id][2];
  function verify(id,data) {
    const actual=data.length===size ? sha256Hex(data) : null;
    check(actual===digest(id) && deviceCRC(data)===profiles[id][1],
      id==='stock' ? t('原厂 BIN 长度或 SHA-256 不匹配，必须使用 FM100B V1.2.0.32。','Factory BIN size or SHA-256 mismatch. Select FM100B V1.2.0.32.')+
        (actual?'\n'+t('实际 SHA-256 ','Actual SHA-256 ')+actual:'') :
      t('差分结果校验失败，请换用完整的配套 CPS 包。','Patch verification failed. Use a complete matching CPS release.'));
  }
  async function inflate(encoded) {
    const stream=new Blob([decodeBase64(encoded)]).stream().pipeThrough(new DecompressionStream('gzip'));
    return new Uint8Array(await new Response(stream).arrayBuffer());
  }
  async function apply(base,id,addresses,encoded) {
    const mask=await inflate(encoded);
    check(mask.length===sector*addresses.length,t('差分长度错误','Invalid patch length'));
    const out=base.slice();
    let cursor=0;
    for(const addr of addresses) {
      const off=addr-first;
      for(let i=0;i<sector;i++) out[off+i]^=mask[cursor++];
      check(!same(out.subarray(off,off+sector),base.subarray(off,off+sector)),t('差分含未变扇区','Unchanged sector in patch'));
    }
    verify(id,out);
    return out;
  }
  async function prepare(bytes) {
    verify('stock',bytes);
    check(typeof HF_DELTA!=='undefined' && typeof DecompressionStream!=='undefined',
      t('缺少配套差分或浏览器不支持解压，请使用新版 Chrome / Edge。','Matching patches or decompression unavailable. Use recent Chrome / Edge.'));
    const images={stock:bytes};
    images.v2=await apply(bytes,'v2',deltaSectors,HF_DELTA.v2);
    images.sync=await apply(images.v2,'sync',syncSectors,HF_DELTA.sync);
    images.dn=await apply(images.sync,'dn',ysfSectors,HF_DELTA.dn);
    images.drive=await apply(images.dn,'drive',driveSectors,HF_DELTA.drive);
    images.reduced=await apply(images.drive,'reduced',reducedSectors,HF_DELTA.reduced);
    images.ysf=await apply(images.sync,'ysf',ysfSectors,HF_DELTA.ysf);
    for(const [id,sectors] of Object.entries(extraSectors)) images[id]=await apply(images.sync,id,sectors,HF_DELTA[id]);
    for(const [id,parent] of Object.entries(original)) images[id]=await apply(images[parent],id,endpoints,HF_DELTA[id]);
    const bank=await inflate(HF_DELTA.bank);
    check(bank.length===bankSize,'HF extension size');
    for(let i=0;i<bank.length;i++) bank[i]^=bytes[i];
    check(sha256Hex(bank)===bankHash && deviceCRC(bank)===bankCRC,'HF extension SHA-256 / CRC');
    images.bank=bank;
    return images;
  }
  const known=crc=>Object.keys(profiles).find(id=>profiles[id][1]===crc);
  // Only recognize exact states after a completed erase/write of a reader sector.
  // Generate recovery options before entering the time-limited serial bridge.
  function recovery(images) {
    const result=new Map();
    for(const [reader,parent] of Object.entries(original)) {
      for(const [from,to] of [[parent,reader],[reader,parent]]) {
        const state=images[from].slice();
        for(const addr of endpoints) {
          const off=addr-first;
          for(const data of [new Uint8Array(sector).fill(255),images[to].subarray(off,off+sector)]) {
            state.set(data,off);
            const crc=deviceCRC(state);
            if(known(crc)) continue;
            const addresses=endpoints.filter(a=>!same(state.subarray(a-first,a-first+sector),images[parent].subarray(a-first,a-first+sector)));
            check(!result.has(crc),t('恢复状态冲突','Ambiguous recovery state'));
            result.set(crc,{target:parent,addresses});
          }
        }
      }
    }
    return result;
  }
  function plan(mode,crc,partial,upgrade=latest) {
    const id=known(crc);
    // A repeat install uses exactly the same sectors. No version-string gate.
    // Every known reader state differs from its parent only in the two
    // endpoint sectors, both covered by the upgrade. Restore stays minimal.
    if(mode==='upgrade' && upgrades.includes(upgrade) && (id || partial.has(crc)))
      return {target:upgrade,addresses:update.slice(),upgrade:true};
    if(mode==='backup') {
      const reader=Object.keys(original).find(key=>original[key]===id);
      if(reader) return {target:reader,addresses:endpoints.slice()};
    }
    if(mode==='restore') {
      if(original[id]) return {target:original[id],addresses:endpoints.slice()};
      if(partial.has(crc)) return partial.get(crc);
    }
    throw Error(t('设备应用区 CRC 不符合本次操作，未擦写。','Incompatible device application CRC. No erase requested. ')+
      hexWord(crc)+(original[id]||partial.has(crc)?t(' 请使用「恢复备份前版本」。',' Use Restore pre-backup version.'):''));
  }

  const encode=s=>new TextEncoder().encode(s);
  const hex=b=>Array.from(b,x=>x.toString(16).padStart(2,'0')).join(' ');
  const word=(b,i=0)=>new DataView(b.buffer,b.byteOffset,b.byteLength).getUint32(i,true);
  const connect=Uint8Array.of(1,224,252,1,0), ack=Uint8Array.of(4,14,5,1,224,252,1,0);
  const verifyRequest=Uint8Array.of(1,224,252,9,16,0,16,1,0,255,95,24,0);
  const crcPrefix=Uint8Array.of(4,14,8,1,224,252,16);
  const closed='OK HF BRIDGE CLOSED\r\n> ';
  const wait='WAIT HF MENU 2s 20s\r\n', ready='OK HF BRIDGE FLASH 115200\r\n';
  function frames(addr,image,bank=false) {
    const base=bank?bankStart:first;
    check(bank ? bankPages.includes(addr) && image.length===bankSize :
      update.includes(addr) && image.length===size,
      t('禁止访问此扇区','Sector not allowed'));
    const address=[addr&255,(addr>>8)&255,(addr>>16)&255,0];
    const ext=[1,224,252,255,244], reply=[4,14,255,1,224,252,244];
    const packet=new Uint8Array(12+sector);
    packet.set([...ext,5,16,7,...address]);
    packet.set(image.subarray(addr-base,addr-base+sector),12);
    return [[Uint8Array.of(...ext,6,0,15,32,...address),Uint8Array.of(...reply,7,0,15,0,32,...address)],
            [packet,Uint8Array.of(...reply,6,0,7,0,...address)]];
  }
  function parseVersions(reply) {
    const live=/^OK FW=([A-Za-z0-9][A-Za-z0-9._+-]{0,62}) HF=(NA|[a-fA-F0-9]{8})\r\n> $/.exec(reply);
    const legacy=/^OK VER=(NA|[a-fA-F0-9]{8}) RX=\d+ BAD=\d+ TIMEOUT=\d+ WRITE_ERR=\d+ DROP=\d+ LOST=\d+\r\n> $/.exec(reply);
    check(live||legacy,t('无法识别版本回包，请确认主控支持串口调试。','Unexpected version reply. Check controller console support.'));
    const raw=live?live[2]:legacy[1];
    // Factory 0x32 means "32". The 2.0.1 family numbers builds in binary.
    const hf=raw==='NA'?null:raw.toUpperCase().match(/../g).map(b=>
      raw.startsWith('02')?parseInt(b,16):b.replace(/^0(?=.)/,'')).join('.');
    return {firmware:live?.[1]||null,hf,cached:!!legacy};
  }
  class WebLink extends RawWebSerial {
    async drainConsole() {
      const end=performance.now()+18000;
      let total=0;
      while(performance.now()<end && total<512*1024) {
        const chunk=await this.readChunk(200);
        if(!chunk) return;
        total+=chunk.length;
      }
      throw Error(t('串口持续输出。若仍在透传页请长按返回键 2 秒，已在调试页请检查编程线。','Serial still active. Hold BACK for 2 seconds in the bridge, or check the cable if already in Serial console.'));
    }
    async until(end,ms,max=256) {
      const deadline=performance.now()+ms;
      let out='';
      while(performance.now()<deadline && out.length<max) {
        out+=String.fromCharCode((await this.readExact(1,deadline-performance.now(),'HF'))[0]);
        if(out.endsWith(end)) return out;
      }
      throw Error(t('主控回复异常或超时','Unexpected or late MCU reply'));
    }
    async sync() {
      await this.drainConsole();
      await this.write(encode('\x15\r'));
      const sync=await this.until('> ',2500);
      if(sync==='\r\n> ') check(await this.until('> ',1500)==='> ','HF console sync');
      else check(sync==='ERR invalid or overlong input\r\n> ',t('未进入串口调试','Serial console not ready'));
    }
    async versions() {
      await this.sync();
      await this.write(encode('version\r'));
      let reply=await this.until('\r\n> ',7000);
      if(reply==='ERR unknown command or arguments; use help\r\n> ') {
        await this.write(encode('hf stats\r'));
        reply=await this.until('\r\n> ',3000);
      }
      return parseVersions(reply);
    }
    async request() {
      await this.sync();
      await this.write(encode('hf bridge flash\r'));
      check(await this.until('\r\n',4000)===wait,t('未收到机身确认提示，请使用支持长按确认的主控并退出实时接收。','Missing MENU prompt. Use a compatible MCU and stop live RX.'));
    }
    async grant() {
      check(await this.until('\r\n',23000)===ready,t('机身未确认或已取消','Panel confirmation expired or cancelled'));
    }
    async checksum(stage,final=false,addr=first,length=size) {
      const request=verifyRequest.slice(), view=new DataView(request.buffer);
      view.setUint32(5,addr,true);
      view.setUint32(9,addr+length-1,true);
      await this.write(request);
      const reply=await this.readExact(11,12000,stage);
      check(same(reply.subarray(0,7),crcPrefix) && (final || !this.buf.length),stage+' · RX '+hex(reply)+' · '+t('预期帧头 ','Expected prefix ')+hex(crcPrefix));
      return word(reply,7);
    }
    async identify() {
      check(!this.buf.length && !await this.readChunk(30),t('透传状态已变化','Bridge state changed'));
      let received=[];
      for(let i=0;i<192;i++) {
        await this.write(connect);
        const deadline=performance.now()+4;
        do {
          const chunk=await this.readChunk(Math.max(1,deadline-performance.now()));
          if(!chunk) break;
          received=received.concat(Array.from(chunk)).slice(-ack.length);
          if(same(received,ack)) {
            // Accept only complete duplicate replies to in-flight CONNECTs.
            let extra=[];
            while(extra.length<=8*ack.length) {
              const more=await this.readChunk(40);
              if(!more) break;
              extra=extra.concat(Array.from(more));
            }
            check(extra.length<=8*ack.length && extra.length%ack.length===0 && extra.every((b,i)=>b===ack[i%ack.length]),
              t('握手后有异常数据','Unexpected bytes after CONNECT')+' · RX '+hex(extra.slice(0,32)));
            const crc=await this.checksum(t('擦写前 CRC','Preflight CRC'));
            this.startBy=performance.now()+2000;
            return crc;
          }
        } while(performance.now()<deadline);
      }
      throw Error(t('HF6853 握手超时，未擦写。','HF6853 handshake timed out before erase.')+' · RX '+(hex(received)||'∅'));
    }
    async bankCheck(image) {
      const pending=[], observed=image.slice();
      for(const addr of bankPages) {
        const off=addr-bankStart;
        const crc=await this.checksum('HF '+hexWord(addr),false,addr,sector);
        if(crc===deviceCRC(image.subarray(off,off+sector))) continue;
        check(crc===blankCRC,t('扩展区有未知内容，停止写入。','Unknown extension data. Write blocked.')+' '+hexWord(addr));
        observed.fill(255,off,off+sector);
        pending.push(addr);
      }
      const actual=await this.checksum('HF extension',false,bankStart,bankSize);
      check(actual===deviceCRC(observed),'HF extension CRC');
      return pending;
    }
    async stageBank(image,crc,report) {
      check(sha256Hex(image)===bankHash,'HF extension SHA-256');
      const addresses=await this.bankCheck(image);
      this.startBy=performance.now()+2000;
      if(!addresses.length) return false;
      const actual=await this.program({bank:true,addresses},image,report);
      check(actual===crc,'HF application changed during extension write');
      return true;
    }
    async program(plan,image,report) {
      for(const [i,addr] of plan.addresses.entries()) {
        report(i,addr);
        const pair=frames(addr,image,plan.bank);
        check(!this.buf.length && !await this.readChunk(30),t('写入前收到多余数据','Unexpected input before sector'));
        if(i===0) check(performance.now()<this.startBy,t('预检已过期，未擦写。','Preflight expired before erase.'));
        for(const [request,expected] of pair) {
          await this.write(request);
          const stage=(request.length===13?t('擦除','Erase'):t('写入','Write'))+' '+hexWord(addr);
          const reply=await this.readExact(expected.length,10000,stage);
          check(same(reply,expected) && !this.buf.length,stage+' · RX '+hex(reply)+' · '+t('预期 ','Expected ')+hex(expected));
        }
      }
      if(plan.bank)
        check(!(await this.bankCheck(image)).length,'HF extension verify');
      if(plan.upgrade && plan.target===latest)
        check(await this.checksum('HF extension',false,bankStart,bankSize)===bankCRC,'HF extension changed');
      return this.checksum(t('写后 CRC','Final CRC'),true);
    }
    async finish() {
      await waitForConsole(this,25000);
    }
    async rx(resume=false) {
      if(resume) await this.sync();
      await this.write(encode('hf bridge rx\r'));
      check(await this.until('\r\n',5000)==='OK HF BRIDGE RX 115200\r\n',t('只读透传启动失败','RX bridge failed'));
    }
    async chunk() {
      if(this.buf.length) { const b=this.buf; this.buf=new Uint8Array(); return b; }
      return this.readChunk(1500);
    }
  }

  // Local bridge uses fixed operations, not a general-purpose serial proxy.
  class LocalLink {
    constructor(path) { this.transport=new LocalPttFlasher(path); }
    post(action,data) { return this.transport.post(action,data); }
    async open() { await this.post('hf-open'); }
    async versions() {
      return parseVersions(new TextDecoder().decode(await this.post('hf-versions')));
    }
    async request() { await this.post('hf-request'); }
    async grant() { await this.post('hf-grant'); }
    async identify() { return word(await this.post('hf-identify')); }
    async stageBank(image,crc,report) {
      const indices=await this.post('hf-bank',image);
      if(!indices.length) return false;
      for(const [i,page] of indices.entries()) {
        report(i,bankPages[page]);
        await this.post('hf-sector',Uint8Array.of(i,0));
      }
      check(word(await this.post('hf-verify'))===crc,'HF application changed during extension write');
      return true;
    }
    async program(plan,image,report) {
      await this.post(plan.upgrade?'hf-update-full':'hf-target',image);
      for(const [i,addr] of plan.addresses.entries()) {
        report(i,addr);
        await this.post('hf-sector',Uint8Array.of(i & 255,i >>> 8));
      }
      return word(await this.post('hf-verify'));
    }
    async finish() { await this.post('hf-finish'); }
    async rx(resume=false) { await this.post(resume?'hf-resume':'hf-rx'); }
    async chunk() { return this.post('hf-data'); }
    async close() { await this.post('hf-close').catch(()=>{}); }
  }

  const capacities=new Map([
    [0x1c7015,2],[0x0b4015,2],[0xc84015,2],[0xc22315,2],
    [0x1c7016,4],[0x0b4016,4],[0x0e4016,4],[0xc84016,4],[0xef4016,4],[0x204016,4],[0x0b4017,8]
  ]);
  // Each UART frame consists of four little-endian words, optional payload and CRC32.
  async function capture(link,images,reader,report,stop) {
    const block=1024, dataTag=0x31444648, endTag=0x31454648;
    let buf=new Uint8Array(), base, jedec, nor, idle=performance.now();
    async function take(n) {
      while(buf.length<n) {
        check(!stop(),t('已停止读取，仍需恢复基带。','Capture stopped. Restore the baseband.'));
        const bytes=await link.chunk();
        if(!bytes?.length) {
          check(performance.now()-idle<12000,t('基带读取超时','Baseband read timeout'));
          continue;
        }
        idle=performance.now();
        const merged=new Uint8Array(buf.length+bytes.length);
        merged.set(buf); merged.set(bytes,buf.length); buf=merged;
      }
      const part=buf.subarray(0,n); buf=buf.subarray(n);
      return part;
    }
    // The NOR reader starts after the ROM has printed its startup banner.
    // Allow only a short preamble. After HFD1, never skip a missing/bad frame.
    let start=await take(4);
    for(let skipped=0;word(start)!==dataTag;skipped++) {
      check(skipped<512 && word(start)!==0x31584648,
        t('基带启动异常或读取程序报告错误','Baseband boot failed or reader reported an error'));
      start=Uint8Array.of(start[1],start[2],start[3],(await take(1))[0]);
    }
    const aligned=new Uint8Array(4+buf.length);
    aligned.set(start); aligned.set(buf,4); buf=aligned;
    for(let pass=0;pass<2;pass++) {
      for(let offset=0;;offset+=block) {
        const header=await take(16);
        const tag=word(header), id=word(header,4), seq=word(header,8);
        if(!nor) {
          check(capacities.has(id) && tag===dataTag,t('未知 NOR 或读取程序未启动','Unknown NOR or reader did not start'));
          jedec=id; base=seq; nor=new Uint8Array(capacities.get(id)<<20);
        }
        const end=offset===nor.length;
        check(tag===(end?endTag:dataTag) && seq===((base+pass)>>>0) && id===jedec && word(header,12)===offset,
          t('基带读取帧缺失、乱序或芯片 ID 变化','Missing or out-of-order frame, or chip ID changed'));
        const payload=await take(end?0:block);
        check(word(await take(4))===crc32(payload,crc32(header)),t('基带备份帧 CRC 错误','Baseband backup frame CRC mismatch'));
        if(end) break;
        if(pass) check(same(payload,nor.subarray(offset,offset+block)),t('两次读取内容不一致','NOR reads differ'));
        else nor.set(payload,offset);
        if(offset%16384===0 || offset+block===nor.length) report(pass+1,offset+block,nor.length);
      }
    }
    // Resume starts directly in RX and identifies the installed reader from
    // both completed passes. The later restore independently checks device CRC.
    if(!reader) reader=Object.keys(original).find(id=>same(nor.subarray(first,first+size),images[id]));
    const parent=original[reader];
    check(parent && same(nor.subarray(first,first+size),images[reader]),t('实读应用与临时读取程序不匹配','Captured application differs from the temporary reader'));
    const restored=nor.slice();
    for(const addr of endpoints) restored.set(images[parent].subarray(addr-first,addr-first+sector),addr);
    verify(parent,restored.subarray(first,first+size));
    const manifest={device:'HF6853',jedec:hexWord(jedec),bytes:nor.length,passes:[base,(base+1)>>>0],
      version:name(parent),pre_install_verified:false,applicationSha256:digest(parent),readerSha256:digest(reader),
      replacedSectorStarts:endpoints.map(hexWord),files:{'nor-captured.bin':sha256Hex(nor),'nor-derived.bin':sha256Hex(restored)},
      note:'Captured with the reader installed. Derived image replaces only the two reader sectors. Private archive, never flash as an update.'};
    return {bytes:buildZip([{name:'nor-captured.bin',data:nor},{name:'nor-derived.bin',data:restored},
      {name:'manifest.json',data:encode(JSON.stringify(manifest,null,2))}]),manifest,reader};
  }

  async function waitForConsole(link,timeout) {
    // The MCU may still forward the newly started application for several
    // seconds after final CRC. Only a complete, quiet console prompt ends it.
    let tail=new Uint8Array();
    const stop=encode('\r\n'+closed), until=performance.now()+timeout;
    while(performance.now()<until) {
      const bytes=await link.chunk();
      if(!bytes?.length) continue;
      const end=bytes.slice(-stop.length);
      const merged=new Uint8Array(tail.length+end.length);
      merged.set(tail); merged.set(end,tail.length);
      tail=merged.slice(-stop.length);
      if(same(tail,stop)) {
        if(!link.readChunk) return; // Local RX is already batched.
        const more=await link.readChunk(80);
        if(!more) return;
        link.buf=more;
        tail=new Uint8Array();
      }
    }
    throw Error(t('未收到完整退出提示，请长按返回键回到串口调试页。','Bridge close timeout. Hold BACK to return to Serial console.'));
  }
  const waitForBack=link=>waitForConsole(link,120000);

  return {size,prepare,verify,known,name,digest,deviceCRC,plan,recovery,WebLink,
    local:path=>new LocalLink(path),capture,waitForBack,frames,original,latest,upgrades};
})();

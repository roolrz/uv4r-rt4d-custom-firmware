'use strict';
class BasebandPort {
  constructor(stock) {
    this.bytes=stock.slice();
    this.writes=[];
    this.bank=new Uint8Array(32768).fill(255);
    this.requests=0;
    this.handshakes=0;
  }
  async open({baudRate}) {
    check(baudRate===115200,'HF baud');
    this.readable=new ReadableStream({start:c=>{this.rx=c;c.enqueue(new Uint8Array(32).fill(0xfd));}});
    this.writable=new WritableStream({write:data=>this.handle(data)});
  }
  async close() {}
  emit(bytes) {
    if(typeof bytes==='string') bytes=new TextEncoder().encode(bytes);
    this.rx.enqueue(bytes.slice(0,2));
    this.rx.enqueue(bytes.slice(2));
  }
  handle(b) {
    const cmd=new TextDecoder().decode(b);
    if(cmd==='\x15\r') return this.emit('\r\n> > ');
    if(cmd==='version\r') return this.emit(this.versionLine);
    if(cmd==='hf stats\r') return this.emit('OK VER=01020032 RX=4 BAD=0 TIMEOUT=0 WRITE_ERR=0 DROP=0 LOST=0\r\n> ');
    if(cmd==='hf bridge flash\r') {
      this.requests++;
      return this.emit('WAIT HF MENU 2s 20s\r\n');
    }
    if(cmd==='hf bridge rx\r') {
      this.emit('OK HF BRIDGE RX 115200\r\n');
      this.emit('\r\nHKLFBOOT......\r\n');
      for(let p=0;p<this.stream.length;p+=3247) this.rx.enqueue(this.stream.subarray(p,p+3247));
      return;
    }
    if(same(b,[1,224,252,1,0])) {
      this.handshakes++;
      return this.emit(Uint8Array.of(4,14,5,1,224,252,1,0));
    }
    if(b.length===13 && same(b.subarray(0,5),[1,224,252,9,16])) {
      const view=new DataView(b.buffer,b.byteOffset), off=view.getUint32(5,true)-0x187000;
      if(off>=0) {
        const end=view.getUint32(9,true)+1-0x187000;
        check(off%4096===0 && end<=32768 && (end-off===4096 || end-off===32768),'extension CRC bounds');
        const n=HF.deviceCRC(this.bank.subarray(off,end));
        return this.emit(Uint8Array.of(4,14,8,1,224,252,16,n,n>>>8,n>>>16,n>>>24));
      }
    }
    if(same(b,[1,224,252,9,16,0,16,1,0,255,95,24,0])) {
      const n=HF.deviceCRC(this.bytes);
      // Actual trace from a reader that booted before the MCU closed FLASH.
      const early=this.final?[13,10,72,75,76,70,66,79,79,84,46,46,46,46,46,46,13,10,72,70,68,49,21,64,200]:[];
      this.emit(Uint8Array.of(4,14,8,1,224,252,16,n,n>>>8,n>>>16,n>>>24,...early));
      if(this.final) this.rx.enqueue(new Uint8Array(4096));
      if(this.final) { this.final=false; setTimeout(()=>this.exit(),50); }
      return;
    }
    const address=b.slice(b.length===13?9:8,b.length===13?13:12);
    const addr=new DataView(address.buffer).getUint32(0,true), mem=addr>=0x187000?this.bank:this.bytes, pos=addr-(mem===this.bank?0x187000:0x11000);
    check(pos>=0 && pos%4096===0 && pos+4096<=mem.length,'app range');
    const prefix=[4,14,255,1,224,252,244];
    if(b.length===13 && same(b.subarray(0,9),[1,224,252,255,244,6,0,15,32])) {
      this.erased=addr;
      mem.fill(255,pos,pos+4096);
      return this.emit(Uint8Array.of(...prefix,7,0,15,0,32,...address));
    }
    check(b.length===4108 && same(b.subarray(0,8),[1,224,252,255,244,5,16,7]) && this.erased===addr,'write layout');
    this.erased=null;
    mem.set(b.subarray(12),pos);
    this.writes.push(addr);
    this.final=true;
    this.emit(Uint8Array.of(...prefix,6,0,7,0,...address));
  }
  exit() { this.emit('\r\nOK HF BRIDGE CLOSED\r\n> '); }
}
async function testHF() {
  const empty=new Map(), bad=new Uint8Array(HF.size);
  await rejects(()=>HF.prepare(bad));
  for(const damaged of [new Uint8Array(520),Uint8Array.of(72,70,88,49),
       Uint8Array.of(72,70,68,49,0x15,0x40,0xc8,0,...new Uint8Array(1036))]) {
    let seen=false;
    await rejects(()=>HF.capture({chunk:async()=>{if(seen) throw Error('overread');seen=true;return damaged;}},
      {},'reader',()=>{},()=>false));
  }
  await rejects(()=>HF.plan('backup',0x12345678,empty));
  await rejects(()=>HF.plan('restore',0x0294a822,empty));
  for(const addr of [0,0x10000,0x11001,0x185fff,0x186000,0x1f0000]) await rejects(()=>HF.frames(addr,bad));
  await rejects(()=>HF.plan('upgrade',0x0294a822,empty,'readerM17'));
  check($('#hfVariant').value===HF.latest && $('#hfVariant').options.length===2,'baseband selector');
  const repeat=HF.plan('upgrade',0xf960fcf8,empty);
  for(const [app,reader,id] of [[0x30f52eb6,0xd368a3e4,'v2'],[0x2b41a16d,0xea3859da,'sync'],[0x8bdc9bb2,0x5a4faca0,'ysf'],[0xdaf5ab4b,0x9912ae95,'dn'],[0x67780608,0x47d6b0fd,'drive'],[0x5838d486,0xc49b8a38,'reduced']]) {
    check(HF.plan('upgrade',app,empty).target===HF.latest,'upgrade to current baseband');
    check(HF.plan('restore',reader,empty).target===id,'restore matching version');
    check(HF.original[HF.plan('backup',app,empty).target]===id,'matching reader');
  }
  check(repeat.target===HF.latest && repeat.addresses.length===373 &&
    same(repeat.addresses,HF.plan('upgrade',0x0294a822,empty).addresses),'same-version reinstall');
  const expected=Array.from({length:373},(_,i)=>0x11000+i*4096);
  check(same([...repeat.addresses].sort((a,b)=>a-b),expected),'complete application, no duplicates or protected sectors');
  check(same(repeat.addresses.slice(-2),[0x11000,0x185000]),'reset and RBL last');
  await rejects(()=>HF.plan('upgrade',0x12345678,empty));
  const port=new BasebandPort(bad);
  let opens=0;
  navigator.serial.requestPort=async()=>{opens++;return port;};
  async function pick(data) {
    const transfer=new DataTransfer();
    transfer.items.add(new File([data],'FM100B_V1.2.0.32_20260130.bin'));
    $('#hfFile').files=transfer.files;
    await $('#hfFile').onchange();
  }
  $('#hfUpgrade').click();
  $('#hfAck').click();
  await pick(bad);
  check($('#hfNext').disabled && $('#hfStatus').textContent.includes('SHA-256') && !opens,'reject impostor before port');
  $('#hfCancel').click();
  await delay(1);
  check(!busy && !$('#hfWizard'),'HF cancel releases page');
  for(const [reply,controller,baseband] of [
    ['OK FW=v1.0.0 HF=02010000','v1.0.0','2.1.0.0'],
    ['OK FW=v0.5.1 HF=0200010D','v0.5.1','2.0.1.13'],
    ['OK FW=v0.5.1 HF=02000107','v0.5.1','2.0.1.7'],
    ['OK FW=v0.5.1-dev.2 HF=02000106','v0.5.1-dev.2','2.0.1.6'],
    ['OK FW=v0.5.0 HF=02000104','v0.5.0','2.0.1.4'],
    ['OK FW=v0.4.2 HF=02000004','v0.4.2','2.0.0.4'],
    ['OK FW=v0.4.0 HF=02000000','v0.4.0','2.0.0.0'],
    ['OK FW=dev HF=NA','dev','未收到版本'],
    ['ERR unknown command or arguments; use help','旧版不支持查询','1.2.0.32（主控缓存）']
  ]) {
    port.versionLine=reply+'\r\n> ';
    $('#hfVersions').click();
    check($('#hfSelect').hidden && !$('#hfNext').disabled,'version query needs no file or write consent');
    $('#hfNext').click();
    for(let i=0;i<300 && $('#hfCancel').hidden;i++) await delay(10);
    const result=$('#hfText').textContent;
    check($('#hfTitle').textContent==='当前固件版本' && result.includes(controller) &&
      result.includes(baseband) && !port.requests && !port.handshakes,'version read: '+$('#hfWizard').innerText);
    $('#hfCancel').click();
    await delay(1);
    check(!busy && !$('#hfWizard'),'version query released');
  }
  if(!hfFixtures.HF_STOCK) return;
  const stock=decodeBase64(hfFixtures.HF_STOCK), imgs=await HF.prepare(stock);
  const partial=HF.recovery(imgs);
  check(partial.size===78,'partial reader states');
  for(const [crc,plan] of partial) {
    check(HF.plan('restore',crc,partial)===plan,'restore state');
    check(HF.plan('upgrade',crc,partial).addresses.length===373,'reader interruption -> upgrade');
  }
  async function wait(condition) {
    for(let i=0;i<2000;i++) {
      if(condition()) return;
      if($('#hfStatus')?.className==='maint-alert') break;
      await delay(10);
    }
    throw Error('HF wizard timeout '+$('#hfWizard')?.innerText);
  }
  async function grant() {
    const before=port.handshakes;
    await wait(()=>$('#hfTitle').textContent.startsWith('2'));
    $('#hfNext').click();
    await wait(()=>$('#hfTitle').textContent.startsWith('3'));
    check($('#hfNext').disabled && before===port.handshakes,'physical confirmation gate');
    port.emit('OK HF BRIDGE FLASH 115200\r\n');
    await wait(()=>!$('#hfNext').disabled);
    check(before===port.handshakes,'no connect until Next');
    $('#hfNext').click();
  }
  async function run(id,mode,stream,target=HF.latest) {
    $('#hfVariant').value=target;
    $('#hfVariant').onchange();
    const resume=mode==='Resume';
    port.bytes=imgs[resume?Object.keys(HF.original).find(key=>HF.original[key]===id):id].slice();
    port.writes=[];
    port.erased=null;
    $('#hf'+mode).click();
    await pick(stock);
    check($('#hfStatus').className==='maint-ok' && $('#hfNext').disabled,'hash and risk gates');
    $('#hfAck').click();
    $('#hfNext').click();
    if(stream) port.stream=decodeBase64(stream);
    if(resume) {
      await wait(()=>$('#hfTitle').textContent.startsWith('2'));
      $('#hfNext').click();
    } else await grant();
    if(id==='stock' && mode==='Upgrade') {
      await wait(()=>$('#hfTitle').textContent.startsWith('2'));
      check(same(port.bank,imgs.bank) && same(port.bytes,stock),'stage before activation');
      check(same(port.writes,Array.from({length:8},(_,i)=>0x187000+i*4096)),'extension page order');
      port.writes=[];
      await grant();
    }
    if(stream) {
      await wait(()=>$('#hfTitle').textContent.startsWith('6'));
      if(resume) check(port.writes.length===0,'resume must not reinstall');
      check(hfArchive.manifest.applicationSha256===HF.digest(id),'backup matches original');
      port.exit();
      await grant();
    }
    await wait(()=>$('#hfStatus').className==='maint-ok' && !$('#hfCancel').hidden);
    check(same(port.bytes,stream?imgs[id]:imgs[target]),'final device image');
    check(same(port.writes,resume?[0x185000,0x11000]:stream?[0x185000,0x11000,0x185000,0x11000]:
      [...expected.slice(1,-1),0x11000,0x185000]),'sector write order');
    $('#hfCancel').click();
    await delay(1);
  }
  const sources=Object.keys(imgs).filter(k=>k!=="bank");
  check(sources.length===26,'all supported images');
  for(const id of sources) await run(id,'Upgrade');
  for(const target of HF.upgrades.slice(1)) await run('reduced','Upgrade',null,target);
  if(hfFixtures.HF_STREAM && hfFixtures.HF_STREAM2) {
    const download=downloadBlob;
    downloadBlob=(bytes,name)=>check(bytes.length>4194304 && name.endsWith('.zip'),'ZIP saved');
    await run('stock','Backup',hfFixtures.HF_STREAM);
    await run('v2','Backup',hfFixtures.HF_STREAM2);
    await run('v2','Resume',hfFixtures.HF_STREAM2);
    let confirmations=sources.length+6+HF.upgrades.length-1;
    for(const id of ['sync','ysf','dn','drive','reduced','digital','conventional','dstar','m17','multi']) {
      const stream=hfFixtures['HF_STREAM_'+id.toUpperCase()];
      if(!stream) continue;
      await run(id,'Backup',stream);
      await run(id,'Resume',stream);
      confirmations+=3;
    }
    downloadBlob=download;
    check(port.requests===confirmations && port.handshakes===confirmations,'fresh confirmation for each restore');
  }
}

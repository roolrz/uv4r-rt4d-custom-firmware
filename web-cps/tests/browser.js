'use strict';
class MockPort {
  getInfo() { return {usbVendorId:0x067b,usbProductId:0x2303}; }
  constructor(data,write=true) {
    this.flash=data.slice();
    this.frames=[];
    this.allow=write;
    this.writes=0;
  }
  async open({baudRate}) {
    check(baudRate===115200,'baud');
    let pending=[];
    this.readable=new ReadableStream({start:c=>{
      this.rx=c;
      if (this.stale) c.enqueue(this.stale);
    }});
    this.writable=new WritableStream({write:bytes=>{
      pending.push(...bytes);
      const length=pending[0]===0x34?5:pending[0]===0x52?4:1028;
      if (pending.length===length) {
        const s=pending.pop();
        check(sum8(pending)===s,'checksum');
        this.handle(pending);
        pending=[];
      }
    }});
  }
  async close() {}
  respond(bytes) {
    this.rx.enqueue(Uint8Array.of(bytes[0]));
    if (bytes.length>1) this.rx.enqueue(Uint8Array.of(...bytes.slice(1),sum8(bytes)^(this.corrupt?1:0)));
  }
  handle(frame) {
    const [cmd,a,b,op]=frame;
    if (cmd===0x34) {
      if (op===0x10) this.respond([6]);
      else if (op===0x11) this.respond([85,86,52,82,this.flash.length===ZONE_SIZE?3:this.flash.length===FULL_SIZE?2:1,+this.allow]);
      else if (op===0x12) { this.crc=a*256+b; this.respond([6]); }
      else check(op===0xee,'exit');
    } else if (cmd===0x52) {
      const n=a*256+b;
      check((n>=8&&n<=11)||(n>=16&&n<=63)||(n>=120&&n<=247)||(n>=376&&n<=583)||(n>=792&&n<=811),'read address');
      this.frames.push(n);
      if (this.drop>0) { this.drop--; return; }
      const offset=(n<12?n-8:n<64?n-12:n<248?n-120+280:n<584?n-376+52:n-792+260)*1024;
      if (this.truncate) this.rx.enqueue(Uint8Array.of(...frame,...this.flash.slice(offset,offset+112)));
      else this.respond([...frame,...this.flash.slice(offset,offset+1024)]);
    } else {
      check(this.allow && !a && b<({144:4,145:48,147:128,148:208,149:20})[cmd],'write address');
      const offset=({144:0,145:1,147:70,148:13,149:65})[cmd]*SECTOR+1024*b;
      this.flash.set(frame.slice(3),offset);
      this.writes++;
      if (b%4===3) {
        const n=offset>>12;
        const phys=n===0?2:n<13?n+3:n<65?n-13+94:n<70?n-65+198:n-70+30;
        check(this.crc===crc16(sector(this.flash,n),65535^phys),'sector checksum');
        this.crc=null;
        if (this.damage) this.flash[offset]^=1;
      }
      this.respond([6]);
    }
  }
}
async function rejects(fn) {
  try { await fn(); } catch { return; }
  throw Error('expected rejection: '+fn);
}
async function testDefaults() {
  const noop=()=>{};
  for (const length of [SIZE,FULL_SIZE,ZONE_SIZE]) {
    const empty=new Uint8Array(length).fill(255);
    const data=defaultCodeplug(empty);
    check(blank(empty) && same(defaultCodeplug(data),data),'non-mutating and idempotent defaults');
    check(same(Project.open(new Project(data).export()).data,data),'editable default project round trip');
    check(fields(data,'settings').dmr==='1' && fields(data,'packet').call==='' && powerMap(data).user===0,'clean identities and power');
    check(fields(data,3).mode==='APRS' && fields(data,3).aprs==='4','APRS listen only');
    for (let i=1;i<=(length===SIZE?3:4);i++) check(fields(data,i).listen==='1','all default memories RX only');
    if (length===SIZE) check(blank(record(data,4)),'no dangling DMR refs on v1');
    else check(entry(data,'C1').number==='9' && entry(data,'G1').members==='1' && fields(data,4).group==='1','default DMR references');
    if (length===ZONE_SIZE) check(entry(data,'Z1').members==='1,2,3,4','default zone references');
  }
  const original=project;
  const broken=new Uint8Array(ZONE_SIZE).fill(0x37);
  broken.set([1,144,0,146,0],0x8e);
  await rejects(()=>new Project(broken));
  const port=new MockPort(broken);
  navigator.serial.requestPort=async()=>port;
  $('#defaults').click();
  check($('#defaultDialog').open && !$('#defaultProceed').disabled && $('#defaultBackup').hidden,'offline preview');
  await $('#defaultProceed').onclick();
  check(radio.ready && !port.writes && $('#defaultProceed').disabled && !$('#defaultBackup').hidden &&
    $('#defaultStatus').textContent.includes('102'),'review damaged codeplug before write');
  $('#defaultCancel').click();
  check(project===original && !port.writes,'cancel defaults preserves project and radio');
  $('#defaults').click();
  $('#defaultAck').click();
  await $('#defaultProceed').onclick();
  check(!radio && port.writes===408 && same(port.flash,project.data) && !project.edits.size,'full default write and verify');
  check(same(port.flash.slice(0x8e,0xa2),broken.slice(0x8e,0xa2)) && port.flash[0x300]===0x37,'keep exclusions and opaque settings');
  for (const [end,size] of [[65*SECTOR,2992],[70*SECTOR,80],[ZONE_SIZE,1072]])
    check(same(port.flash.slice(end-size,end),broken.slice(end-size,end)),'preserve reserved tail');
  check(blank(record(port.flash,1024)) && !entry(port.flash,'C10000') && !entry(port.flash,'G255') &&
    !entry(port.flash,'Z250') && !fields(port.flash,'packet').position,'clear damaged records');
  await $('#read').onclick();
  $('#defaults').click();
  check($('#defaultProceed').disabled && $('#defaultWarning').hidden && $('#defaultStatus').textContent.includes('无需写入'),'skip identical data');
  $('#defaultCancel').click();
  await $('#close').onclick();
  const erased=new MockPort(new Uint8Array(SIZE).fill(255));
  navigator.serial.requestPort=async()=>erased;
  await $('#read').onclick();
  check(radio?.ready && $('#write').disabled && $('#notice').textContent.includes('默认写频配置'),'invalid settings recovery route');
  erased.flash[SIZE-1]=1; // changed after the preview in a sector that would be skipped
  await rejects(()=>radio.programDefaults(noop));
  check(!erased.writes,'reject stale snapshot');
  erased.flash[SIZE-1]=255;
  await radio.readSnapshot(noop);
  erased.damage=true;
  await rejects(()=>radio.programDefaults(noop));
  check(erased.writes===4,'default write stops on readback mismatch');
  await $('#close').onclick();
  show(original);
  return port.flash;
}
async function tests() {
  const noop=()=>{};
  const original=project.base;
  $('tr.selected').dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowDown'}));
  check(key===2 && document.activeElement===$('tr.selected'),'keyboard channel navigation');
  $('[data-zone=Z1]').click();
  check([...$('tbody').rows].map(r=>r.dataset.slot).join()==='1,2,4','zone member order');
  $('#down').click();
  check(entry(project.data,'Z1').members==='2,1,4' && project.sectors().join()==='70','zone reorder isolated');
  $('#revert').click();
  check(same(project.data,original) && !project.edits.size,'zone undo');
  $('#duplicate').click();
  const controls=$('form').elements;
  check(key===9 && pending && controls.listen.value==='1' && controls.tt.value==='88.5','RX-only copy');
  $('#duplex').value='-';
  $('#duplex').dispatchEvent(new Event('change'));
  controls.rx.value='439.51250';
  controls.rx.dispatchEvent(new Event('input',{bubbles:true}));
  check(controls.tx.readOnly && controls.tx.value==='434.51250','negative offset');
  $('#offset').value='0.000001';
  $('#offset').dispatchEvent(new Event('input',{bubbles:true}));
  check(!$('form').checkValidity() && !controls.tx.value,'invalid offset');
  $('#offset').value='0.6';
  $('#duplex').value='+';
  $('#duplex').dispatchEvent(new Event('change'));
  check(controls.tx.value==='440.11250','positive offset');
  $('#duplex').value='simplex';
  $('#duplex').dispatchEvent(new Event('change'));
  check(controls.tx.value===controls.rx.value && $('#offset').value==='0.00000','simplex');
  $('#save').click();
  check(fields(project.data,9)?.tx==='439.51250' && fields(project.data,9).listen==='1','save copied channel');
  show(new Project(original,true));
  $('tr[data-slot="2"]').click();
  controls.name.value='数字测试';
  $('#newTG').click();
  const tg=$('#tgForm');
  tg.elements.alias.value='新组';
  tg.elements.number.value='9';
  tg.requestSubmit();
  check($('#talkgroup').open && $('#tgError').textContent && !project.edits.size,'reject duplicate TG');
  tg.elements.number.value='46001';
  tg.requestSubmit();
  check(!$('#talkgroup').open && controls.name.value==='数字测试' && controls.contact.value==='3' && pending,'inline TG preserves draft');
  $('#save').click();
  check(fields(project.data,2).contact==='3' && entry(project.data,'C3').number==='46001','new TX target');
  show(new Project(original,true));
  const editInput=(k,v)=>{
    const el=$('#edit').elements.namedItem(k);
    el.value=v;
    el.dispatchEvent(new Event('input',{bubbles:true}));
  };
  editInput('name','本地测试');
  $('tr[data-slot="2"]').click();
  check(fields(project.data,1).name==='本地测试' && !pending,'auto save on navigation');
  $('#revert').click();
  check(same(project.data,original),'undo normal edit');
  $('#redo').click();
  check(fields(project.data,1).name==='本地测试','redo normal edit');
  editInput('rx','43.');
  $('tr[data-slot="3"]').click();
  check(key===3 && !$('#draftJump').hidden && $('#download').disabled,'invalid draft retained');
  $('#draftJump').click();
  check($('#edit').elements.rx.value==='43.' && pending,'draft restored');
  $('#undo').click();
  check($('#draftJump').hidden && !pending,'discard draft only');
  show(new Project(original,true));
  const csv=csvFor(visibleSlots());
  check(same(csvProject(csv,true).next.data,original),'CSV round trip');
  check(csvFor([6]).includes('"APRS"'),'APRS export uses an independent mode');
  const packetImport=csvProject('name,mode,rx,aprs\nAPRS,APRS,144.64,2',false);
  const appended=fields(packetImport.next.data,9);
  check(appended.mode==='APRS' && appended.listen==='1' && appended.aprs==='4','APRS append is RX only');
  const legacyImport=csvProject('name,mode,rx,aprs\nData,FM,144.64,4',false);
  check(fields(legacyImport.next.data,9).mode==='APRS','legacy FM packet import');
  const imported=csvProject('name,mode,rx,tx\r\n"A,""B",FM,438.1,433.1',false);
  check(fields(imported.next.data,9).name==='A,"B' && fields(imported.next.data,9).listen==='1','CSV quotes and RX-only');
  await rejects(()=>csvProject('name,mode,rx\nOne,FM,438.1\nBad,FM,4444',false));
  check(same(project.data,original),'atomic invalid CSV');
  $('#pickAll').click();
  check(picked.size===8,'select visible');
  $('#batch').click();
  $('#multiForm').elements.skip.value='1';
  $('#multiForm').elements.zone.value='Z1';
  $('#multiForm').elements.slot.value='2';
  $('#multiForm').elements.tt.value='123.0';
  $('#multiForm').requestSubmit();
  check(!$('#multi').open && fields(project.data,1).tt==='123.0' && fields(project.data,2).slot==='2' &&
    fields(project.data,5).skip==='1' && entry(project.data,'Z1').members.split(',').length===8,'batch fields '+$('#multiError').textContent);
  $('#revert').click();
  check(same(project.data,original),'batch undo');
  $('#redo').click();
  check(fields(project.data,2).slot==='2','batch redo');
  show(new Project(original,true));
  $('#csvIn').click();
  $('#csvText').value='name,mode,rx\nDemo,FM,145.500';
  $('#multiForm').requestSubmit();
  check(fields(project.data,9)?.name==='Demo','CSV dialog');
  $('#revert').click();
  check(same(project.data,original),'CSV undo');
  show(new Project(original,true));
  const firstRow=$('tr.selected');
  firstRow.dispatchEvent(new KeyboardEvent('keydown',{key:'F2'}));
  const inline=$('.cellEdit');
  inline.value='行内编辑';
  inline.dispatchEvent(new Event('input',{bubbles:true}));
  inline.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter'}));
  check(fields(project.data,1).name==='行内编辑','inline edit');
  $('#revert').click();
  $('[data-zone=Z1]').click();
  $('#add').click();
  editInput('name','新信道');
  $('#save').click();
  check(entry(project.data,'Z1').members==='1,2,4,9' && !!$('tr[data-slot="9"]'),'new member in active zone');
  $('#revert').click();
  check(same(project.data,original),'zone and channel single undo');
  show(new Project(original,true));
  const drag=(from,to)=>{
    const dataTransfer=new DataTransfer();
    from.dispatchEvent(new DragEvent('dragstart',{dataTransfer}));
    to.dispatchEvent(new DragEvent('drop',{dataTransfer}));
  };
  drag($('tr[data-slot="3"]'),$('[data-zone=Z1]'));
  check(entry(project.data,'Z1').members==='1,2,4,3','drop on zone');
  $('[data-zone=Z1]').click();
  drag($('tr[data-slot="3"]'),$('tr[data-slot="1"]'));
  check(entry(project.data,'Z1').members==='3,1,2,4','drop within zone');
  $('#revert').click();
  $('#revert').click();
  check(same(original,project.data),'undo both drops');
  const clip=new DataTransfer();
  document.body.dispatchEvent(new ClipboardEvent('copy',{clipboardData:clip,bubbles:true}));
  check(clip.getData('text/plain').startsWith('channel,name,mode,rx,'),'copy channels');
  document.body.dispatchEvent(new ClipboardEvent('paste',{clipboardData:clip,bubbles:true}));
  check($('#multi').open && $('#csvText').value.includes('本地中继'),'paste to preview');
  $('#multiCancel').click();
  show(new Project(original,true));
  const v1=new Project(original.slice(0,SIZE));
  v1.save(1,{...fields(v1.data,1),name:'兼容'});
  const upgrade=v1.withDirectory(original);
  check(same(upgrade.data.subarray(0,SIZE),v1.data) && entry(upgrade.data,'C2').number==='460','upgrade v1');
  await rejects(()=>v1.save('C1',{name:'无表',kind:'1',number:'9'}));
  check($('#write').disabled && $('tbody').rows.length===8,'demo');
  check(crc16(new TextEncoder().encode('123456789'))===0x906e,'X25');
  const vector=Uint8Array.from({length:4096},(_,i)=>45+(i>>10));
  check(crc16(vector,65535^15)===0xc6ed,'firmware test vector');
  const legacyRadio=new Radio(new MockPort(original.slice(0,SIZE)));
  await legacyRadio.open();
  const basic=await legacyRadio.readAll(noop);
  check(basic.data.length===SIZE && legacyRadio.port.frames.length===52,'v1 read');
  await rejects(()=>legacyRadio.program(upgrade,noop));
  await legacyRadio.close();
  const switchMode=mode=>{
    const el=$('form').elements.mode;
    el.value=mode;
    el.dispatchEvent(new Event('change',{bubbles:true}));
  };
  const fixture=original.slice();
  update(fixture,18,{...defaults('FM'),name:'模拟测试',rx:'433.50000',tx:'433.50000',power:'1'});
  const ssb=record(fixture,18);
  ssb[4]=0x20;
  ssb[3]=0x88;
  ssb[23]=1;
  show(new Project(fixture,true));
  $('tr[data-slot="18"]').click();
  check($('form').elements.mode.value==='SSB' && !$('#save').hidden,'native modulation editable');
  $('form').elements.name.value='测试18';
  $('#save').click();
  check(same(record(project.data,18).slice(0,32),ssb.slice(0,32)),'keep native modulation');
  switchMode('FM');
  $('form').elements.rt.value='88.5';
  switchMode('DMR');
  check(!$('form').elements.contact.value,'explicit TX target');
  switchMode('FM');
  check($('form').elements.rt.value==='88.5','keep draft tones');
  $('#save').click();
  const fm18=fields(project.data,18);
  check(fm18.mode==='FM' && fm18.rx==='433.50000' && fm18.power==='1' && fm18.listen==='1' &&
    fm18.skip==='1' && fm18.name==='测试18' && !record(project.data,18)[23],'SSB to FM');
  $('#undo').click();
  check(same(project.data,fixture),'restore raw record');
  $('tr[data-slot="6"]').click();
  switchMode('DMR');
  $('#save').click();
  check($('#error').textContent && same(project.data,fixture),'no silent target');
  $('form').elements.contact.value='2';
  $('form').elements.group.value='1';
  $('form').elements.color.value='11';
  $('form').elements.slot.value='2';
  $('#save').click();
  const converted=fields(project.data,6);
  check(converted.mode==='DMR' && converted.contact==='2' && converted.group==='1' &&
    converted.color==='11' && converted.slot==='2' && converted.listen==='1' &&
    signalMode(mdcMap(project.data),channelModes(project.data),5)===0,'FM to DMR clears APRS');
  check(same(project.data,Project.open(project.export()).data),'converted channel export');
  $('#undo').click();
  check(same(project.data,fixture),'restore APRS after conversion');
  switchMode('YSF');
  const y=$('form').elements;
  check(y.tx.readOnly && y.listen.value==='1' && !y.color && !y.signal && !y.contact && $('#duplex').value==='simplex','DN simplex editor');
  y.rx.value='145.50000';
  y.rx.dispatchEvent(new Event('input',{bubbles:true}));
  check(y.tx.value===y.rx.value,'YSF simplex tracking');
  $('#duplex').value='-';
  $('#duplex').dispatchEvent(new Event('change'));
  $('#offset').value='0.60000';
  $('#offset').dispatchEvent(new Event('input'));
  check(y.tx.value==='144.90000','DN repeater negative shift');
  $('#duplex').value='+';
  $('#duplex').dispatchEvent(new Event('change'));
  check(y.tx.value==='146.10000','DN repeater positive shift');
  y.txTimeout.value='22';
  y.power.value='1';
  y.listen.value='0';
  $('#save').click();
  check($('#error').textContent && same(project.data,fixture),'no TX with blank YSF callsign');
  y.ysfCall.value='bg1abc-1';
  y.rxDgid.value='00';
  y.txDgid.value='99';
  $('#save').click();
  const dn=fields(project.data,6), ysfRecord=record(project.data,6).slice();
  check(dn.mode==='YSF' && dn.rxDgid==='0' && dn.txDgid==='99' && dn.ysfCall==='BG1ABC-1' &&
    dn.listen==='0' && signalMode(mdcMap(project.data),channelModes(project.data),5)===0,'APRS to YSF');
  check(dn.tx==='146.10000' && dn.power==='1' && dn.txTimeout==='22','DN split high 300s');
  check(fields(batchProject([6],{txTimeout:'0'}).data,6).txTimeout==='0','disable TOT');
  check(same(project.data,Project.open(project.export()).data),'YSF codeplug round trip');
  const csvYsf=csvProject(csvFor([6]),true);
  check(same(record(csvYsf.next.data,6),ysfRecord),'YSF CSV round trip');
  check(fields(batchProject([6],{rxDgid:'17'}).data,6).rxDgid==='17','YSF batch');
  const movedYsf=project.rearrange(6,2);
  check(same(record(movedYsf.data,2),ysfRecord) && fields(movedYsf.data,6).mode==='DMR','YSF move');
  for (const invalid of [{txDgid:'100'},{rxDgid:'-1'},{ysfCall:'BG 1'},{ysfCall:'12345678901'},{tx:'438.50000'},{txTimeout:'64'}])
    await rejects(()=>project.fork().save(6,{...dn,...invalid}));
  for (const i of [0,5,13,16,19,30]) {
    const bad=ysfRecord.slice(); bad[i]^=1;
    check(channel(bad).mode==='锁定','corrupt YSF record');
  }
  const rxOnly=project.fork();
  rxOnly.save(6,{...dn,listen:'1',ysfCall:''});
  check(fields(rxOnly.data,6).ysfCall==='','RX only without a call');
  const convertedFm=new Project(project.data.slice(),true);
  convertedFm.save(6,defaults('FM'));
  check(record(convertedFm.data,6).slice(17,32).every(v=>!v),'clear YSF extension');
  $('#undo').click();
  check(same(project.data,fixture),'undo YSF');
  const dvRecords=[];
  for (const [mode,values,invalid] of [
    ['NXDN',{ran:'63',radioId:'65535',targetId:'1234',individual:'1'},[{ran:'64'},{radioId:'65536'},{targetId:'0'}]],
    ['P25',{nac:'293',radioId:'1193046',targetId:'65535'},[{nac:'1GG'},{radioId:'16777216'},{targetId:'65536'}]],
    ['DSTAR',{myCall:'N0TEST/P',urCall:'CQCQCQ'},[{myCall:'TOO-LONG'},{urCall:''}]],
    ['M17',{can:'15',myCall:'M17-TEST1',urCall:'@ALL'},[{can:'16'},{myCall:'@ALL'},{urCall:'0123456789'}]]
  ]) {
    switchMode(mode);
    const inputs=$('form').elements;
    check(inputs.listen.value==='1' && !inputs.signal && !inputs.contact && !inputs.ysfCall,mode+' editor');
    $('#duplex').value='split';
    $('#duplex').dispatchEvent(new Event('change'));
    for(const [k,v] of Object.entries({...values,rx:'145.50000',tx:'146.10000',listen:'0',power:'1',txTimeout:'22'}))
      inputs[k].value=v;
    $('#save').click();
    const item=fields(project.data,6), raw=record(project.data,6).slice();
    check(item.mode===mode && item.listen==='0' && Object.keys(values).every(k=>item[k]===values[k]),
      mode+' fields '+$('#error').textContent);
    dvRecords.push(...raw);
    check(same(raw,record(csvProject(csvFor([6]),true).next.data,6)),mode+' CSV round trip');
    check(same(project.data,Project.open(project.export()).data),mode+' project round trip');
    check(same(raw,record(project.rearrange(6,2).data,2)),mode+' move');
    if (mode==='M17') {
      const long=batchProject([6],{urCall:'M17-TEST2'});
      check(fields(long.data,6).urCall==='M17-TEST2','M17 ninth UR character');
    }
    for (const bad of [...invalid,{tx:'438.5'}]) await rejects(()=>project.fork().save(6,{...item,...bad}));
    raw[17]^=1;
    check(channel(raw).mode==='锁定',mode+' CRC');
    $('#undo').click();
    check(same(project.data,fixture),'undo '+mode);
  }

  $('tr[data-slot="1"]').click();
  const initialTx=$('form').elements.tx.value, initialListen=$('form').elements.listen.value;
  switchMode('YSF');
  check($('form').elements.tx.value===initialTx && $('form').elements.listen.value==='1','keep split on conversion');
  switchMode('FM');
  check($('form').elements.tx.value===initialTx && $('form').elements.listen.value===initialListen,'restore repeater draft');
  $('#undo').click();
  $('tr[data-slot="2"]').click();
  switchMode('FM');
  $('form').elements.signal.value='1';
  $('form').elements.tt.value='D023I';
  $('#save').click();
  const fm2=fields(project.data,2);
  check(fm2.mode==='FM' && fm2.mdcEnabled==='1' && fm2.tt==='D023I' &&
    record(project.data,2).slice(17,26).every(x=>!x),'DMR to FM');
  show(new Project(original,true));
  const port=new MockPort(original);
  port.stale=Uint8Array.of(0xf8,0xf8);
  port.drop=2;
  let optionsUsed;
  Object.defineProperty(navigator,'serial',{value:{requestPort:async options=>{
    optionsUsed=options;
    return port;
  }}});
  const wch={usbVendorId:0x1a86,usbProductId:0x7523};
  port.getInfo=()=>wch;
  await $('#read').onclick();
  check(!optionsUsed.filters && $('#state').textContent.includes('WCH CH340'),'unfiltered Web Serial');
  check(adapterName({usbVendorId:0x067b,usbProductId:0x2303})==='PL2303','PL2303 name');
  check(!project.demo && radio.ready && same(project.base,original),'read');
  check(port.frames.length===410 && port.frames.slice(0,4).join()==='8,8,8,9','silent retry');
  // Use the actual channel controls and keep a byte-for-byte reference.
  $('tbody').rows[5].click();
  $('#up').click();
  check(key===5 && fields(project.data,5).aprs==='4' && fields(project.data,6).aprs==='0','move APRS');
  $('#down').click();
  check(same(project.data,original),'inverse swap');
  const previousConfirm=window.confirm;
  window.confirm=()=>true;
  $('#remove').click();
  check(blank(record(project.data,6)) && signalMode(mdcMap(project.data),channelModes(project.data),5)===0,'delete signal');
  $('#write').click();
  check($('#summary').textContent.includes('删除 1') && $('#diff').textContent.includes('删除 信道 6'),'structured deletion');
  check($('pre').textContent.includes('删除 信道 6'),'deletion preview');
  $('#cancel').click();
  $('#revert').click();
  check(same(project.data,original),'undo deletion');
  const raw=original.slice();
  record(raw,1)[29]=117;
  record(raw,86).set(record(raw,2));
  const moved=new Project(raw);
  moved.save(1,{...fields(raw,1),power:'3',mdcEnabled:'1',name:'移动测试'});
  const sorted=moved.rearrange(1,86);
  check(same(record(sorted.data,86),record(moved.data,1)) && fields(sorted.data,86).power==='3' &&
    fields(sorted.data,86).mdcEnabled==='1' && fields(sorted.data,1).mode==='DMR','preserve opaque fields');
  const deleted=sorted.rearrange(86);
  check(blank(record(deleted.data,86)) && !powerMap(deleted.data).levels[85],'remove power');
  check(same(Project.open(sorted.export()).data,sorted.data) && same(Project.open(deleted.export()).data,deleted.data),'reorder export');
  await rejects(()=>new Project(original,false,new Map([[1,2]])));
  $('tbody').rows[0].click();
  window.confirm=previousConfirm;
  check($('form').elements.power.options.length===4,'power choices');
  $('form').elements.power.value='3';
  $('#save').click();
  $('[data-page=settings]').click();
  const device=$('form').elements;
  check(device.lightTime.selectedOptions[0].text==='15 秒' && device.autoLock.options[0].text==='关闭' &&
    device.lightTime.options[63].text==='15 分 15 秒','stock time encoding');
  const choices={backlight:'0',light:'1',lightTime:'4',autoLock:'6',contrast:'50',sql:'0',
    fmMic:'31',fmSpeaker:'63',glitch:'10',dmrSql:'16'};
  for (const [k,v] of Object.entries(choices)) device[k].value=v;
  device.backlight.dispatchEvent(new Event('change',{bubbles:true}));
  check($('#inputs').textContent.includes('当前背光不亮'),'backlight warning');
  $('#save').click();
  const expectedDevice=project.base.slice();
  for (const [at,value] of [[0x5f,6],[0x60,0],[0x61,1],[0x62,4],[0xe9,50],[0x102,0],
    [0x105,31],[0x106,63],[0x114,10],[0x193,16]]) expectedDevice[at]=value;
  check(same(project.data.slice(0,0x200),expectedDevice.slice(0,0x200)),'device offsets');
  check(same(Project.open(project.export()).data,project.data),'device export');
  $('#undo').click();
  for (const [name,[,limit]] of Object.entries(deviceBytes))
    await rejects(()=>project.save('settings',{...fields(original,'settings'),[name]:String(limit+1)}));
  const legacy=original.slice();
  legacy[0x5f]=255;
  update(legacy,'settings',{light:'1',sql:'4',dmr:'1234567'});
  check(legacy[0x5f]===255 && legacy[0x61]===1,'legacy settings preserve unknown');
  $('form').elements.userPower.value='2';
  $('#save').click();
  tabs[0].click();
  project.save(2,{...fields(project.data,2),power:'2'});
  check(fields(project.data,1).power==='3' && fields(project.data,2).power==='2' &&
    fields(project.data,'settings').userPower==='2','shared FM, fixed DMR');
  check(project.sectors().join()==='0' && project.data[POWER_OFFSET+6]===0x34,'packed powers');
  check(same(Project.open(project.export()).data,project.data),'power export');
  project.save(2,null);
  project.save('settings',null);
  project.save(1,null);
  check(same(original,project.data),'power undo');
  const log=original.slice();
  function panelEntry(at,word) {
    view(log).setUint16(at,word,true);
    view(log).setUint16(at+2,crc16(log.subarray(at,at+2)),true);
  }
  panelEntry(POWER_LOG,0xb400);
  panelEntry(POWER_LOG+4,0xa801);
  panelEntry(POWER_LOG+8,0xb002);
  panelEntry(POWER_LOG+12,0xc002);
  check(fields(log,1).power==='3' && fields(log,2).power==='2' &&
    fields(log,'settings').userPower==='2','panel power log');
  const panel=new Project(log);
  panel.save(2,{...fields(log,2),name:'TEST'});
  check(same(sector(panel.data,0),sector(log,0)),'preserve log on name edit');
  panel.save(2,{...fields(panel.data,2),power:'1'});
  check(fields(panel.data,2).power==='1' && channel(record(panel.data,2)).power==='1' &&
    fields(panel.data,1).power==='3' && blank(panel.data.subarray(POWER_LOG,MDC_OFFSET)),'compact log');
  panel.save(2,null);
  check(same(log,panel.data),'restore log on undo');
  panel.save('settings',{...fields(log,'settings'),compactPower:'1'});
  check(blank(panel.data.subarray(POWER_LOG,MDC_OFFSET)) && fields(panel.data,2).power==='2' &&
    fields(panel.data,'settings').userPower==='2' && same(Project.open(panel.export()).data,panel.data),'log compact');
  panel.save('settings',null);
  check(same(panel.data,log),'undo compact');
  const bad=log.slice();
  bad[POWER_LOG]^=1;
  check(!powerMap(bad),'power CRC');
  await rejects(()=>new Project(bad).save(1,{...fields(bad,1),power:'3'}));
  render();
  check($('form').elements.signal.value==='0','default off');
  $('form').elements.signal.value='1';
  $('#save').click();
  check(project.sectors().join()==='0' && project.data[MDC_OFFSET+6]===1,'only settings sector changed');
  check(fields(project.data,3).mdcEnabled==='0' && !('mdcEnabled' in fields(project.data,2)),'isolated');
  project.save(8,{...fields(project.data,8),mdcEnabled:'1'});
  project.save(1024,{...defaults('FM'),mdcEnabled:'1'});
  check(project.data[MDC_OFFSET+6]===129 && project.data[EXT-3]===128,'slot boundaries');
  project.save(8,null);
  project.save(1024,null);
  $('#undo').click();
  check(!project.sectors().length && same(original,project.data),'undo restores erased bytes');
  $('form').elements.signal.value='1';
  $('form').elements.name.value='中文 MMDVM';
  $('form').elements.rt.value='D023I';
  $('#save').click();
  check(fields(project.data,1).rt==='D023I' && fields(project.data,1).name==='中文 MMDVM','FM');
  $('#add').click();
  $('select[name=mode]').value='DMR';
  $('select[name=mode]').dispatchEvent(new Event('change'));
  $('form').elements.id.value='1234567';
  $('#save').click();
  check(fields(project.data,9).id==='1234567' && fields(project.data,9).listen==='1','new DMR');
  $('[data-page=settings]').click();
  $('form').elements.dmr.value='16776415';
  $('#save').click();
  check(view(project.data).getUint32(0x180,true)===0x16776415,'BCD');
  $('[data-page=mdc]').click();
  $('form').elements.mdc.value='12af';
  $('#save').click();
  check(!$('form').elements.call,'MDC independent');
  $('[data-page=packet]').click();
  check(!$('form').elements.mdc,'APRS independent');
  $('form').elements.position.value='3112.00N/12130.00E-';
  $('#save').click();
  const ext=fields(project.data,'packet');
  $('#undo').click();
  check(fields(project.data,'packet').mdc==='12AF' && !fields(project.data,'packet').position,'APRS undo independent');
  $('form').elements.position.value=ext.position;
  $('#save').click();
  check(ext.mdc==='12AF' && ext.position==='3112.00N/12130.00E-','packet');
  check(fields(project.data,1).mdcEnabled==='1','settings preserved channel flags');
  check(fields(project.data,6).aprs==='4','listening demo');
  tabs[0].click();
  $('#filter').value='APRS';
  table();
  check($('tbody').rows.length===1 && $('tbody').textContent.includes('监听'),'APRS filter');
  $('tbody').rows[0].click();
  check($('form').elements.mode.value==='APRS' && !$('form').elements.signal &&
    !$('form').elements.rt && !$('form').elements.narrow && fields(project.data,6).mode==='APRS',
    'APRS is a separate channel type');
  check($('form').elements.aprsMode.value==='4' && $('.signal-info').textContent.includes('接收记录'),
    'APRS RX-only round trip');
  switchMode('FM');
  const signal=$('form').elements.signal;
  check(Array.from(signal.options,o=>o.text).join('/')==='无/MDC1200','FM signaling');
  signal.value='1';
  signal.dispatchEvent(new Event('change'));
  check(!$('form').elements.aprsMode && $('#inputs .signal-info:last-child').textContent.includes('仅接收 MDC1200 ID'),
    'RX-only MDC summary excludes APRS');
  switchMode('APRS');
  const operation=$('form').elements.aprsMode;
  check(operation.value==='4','APRS mode retained');
  operation.value='2';
  operation.dispatchEvent(new Event('change'));
  check($('.warning').textContent.includes('只收'),'PTT warning');
  $('form').elements.listen.value='0';
  operation.dispatchEvent(new Event('change'));
  check($('.warning').textContent.includes('呼号'),'missing callsign');
  $('.signal-info button').click();
  check(page==='packet' && fields(project.data,6).aprs==='2','jump to packet profile');
  await rejects(()=>radio.program(project,noop));
  check(!port.writes,'invalid APRS blocks program');
  $('form').elements.call.value='test-1';
  $('form').elements.via1.value='wide1-1';
  $('form').elements.via2.value='wide2-1';
  $('.coords').children[0].value='-31.2';
  $('.coords').children[1].value='121.5';
  $('.coords button').click();
  check($('form').elements.position.value==='3112.00S/12130.00E-','decimal degrees');
  $('form').elements.target.value='test-2';
  $('form').elements.text.value='Hello!';
  $('#save').click();
  check(fields(project.data,'packet').via2==='WIDE2-1','path');
  $('.channels button:last-child').click();
  check(key===6 && $('form').elements.mode.value==='APRS' && $('form').elements.aprsMode.value==='2','channel round trip');
  $('#filter').value='';
  project.save(8,{...fields(project.data,8),aprs:'3'});
  checkPackets(project);
  const panelMode=project.data.slice();
  view(panelMode).setUint16(MODE_LOG,0xb005,true);
  view(panelMode).setUint16(MODE_LOG+2,crc16(panelMode.subarray(MODE_LOG,MODE_LOG+2)),true);
  check(fields(panelMode,6).aprs==='4','panel overrides mode');
  const linked=new Project(panelMode);
  linked.save(6,{...defaults('FM'),...fields(panelMode,6),mode:'FM',mdcEnabled:'1',aprs:'0'});
  check(fields(linked.data,6).mdcEnabled==='1' && fields(linked.data,8).aprs==='3','switch to MDC');
  linked.save(6,null);
  check(same(linked.data,panelMode),'restore panel journal');
  panelMode[MODE_LOG]^=2;
  check(!channelModes(panelMode),'bad mode log');
  await rejects(()=>new Project(panelMode).save(6,fields(project.data,6)));
  await rejects(()=>project.save(2,{...fields(project.data,2),aprs:'4'}));
  const damaged=project.data.slice();
  damaged[MDC_OFFSET+6]^=2;
  check(!('mdcEnabled' in fields(damaged,1)),'bad map locked');
  await rejects(()=>update(damaged,1,fields(project.data,1)));
  const old=new Project(damaged);
  old.save(1,{...fields(damaged,1),name:'FM'});
  check(same(sector(old.data,0),sector(damaged,0)),'unknown map preserved');
  const unknown=project.data.slice();
  unknown[EXT+8]^=2;
  check(!fields(unknown,'packet'),'bad CRC');
  await rejects(()=>update(unknown,'packet',ext));
  await rejects(()=>project.save('packet',{...ext,position:'9112.00N/12130.00E-'}));
  await rejects(()=>project.save(1,{...fields(project.data,1),tx:'450.000001'}));
  project.save(1,{...fields(project.data,1),power:'3'});
  project.save(2,{...fields(project.data,2),power:'2'});
  project.save('settings',{...fields(project.data,'settings'),userPower:'1',...choices});
  check(fields(project.data,1).mdcEnabled==='1' && fields(project.data,'packet').mdc==='12AF','independent extensions');
  project.save(86,{...defaults('FM'),name:'跨扇区'});
  check(project.sectors().join()==='0,1,2','sector crossing');
  $('[data-page=contacts]').click();
  $('#createEntry').click();
  $('form').elements.name.value='测试组';
  $('form').elements.number.value='12345';
  $('#save').click();
  check(entry(project.data,'C3').kind==='1' && view(entryBytes(project.data,'C3')).getUint32(1,true)===0x12345,'packed talkgroup');
  $('[data-page=groups]').click();
  $('#createEntry').click();
  $('form').elements.name.value='接收测试';
  $('#members input[value="3"]').click();
  $('#save').click();
  check(entry(project.data,'G2').members==='3' && view(entryBytes(project.data,'G2')).getUint16(16,true)===2,'zero based member');
  tabs[0].click();
  $('#search').value=$('#filter').value='';
  table();
  $('tbody').rows[1].click();
  $('form').elements.contact.value='3';
  $('form').elements.group.value='2';
  $('#save').click();
  check(fields(project.data,2).contact==='3' && fields(project.data,2).group==='2','channel target');
  $('[data-page=contacts]').click();
  $('#entries tr:last-child').click();
  window.confirm=()=>true;
  $('#deleteEntry').click();
  window.confirm=previousConfirm;
  check(entry(project.data,'C3') && $('#deleteEntry').disabled && $('#inputs').textContent.includes('信道 2'),'block linked deletion');
  const invalid=Project.open(project.export());
  invalid.save('C3',{name:'个人',kind:'0',number:'12'});
  await rejects(()=>radio.program(invalid,noop));
  check(!port.writes,'block private in RX group');
  const boundary=Project.open(project.export());
  boundary.save('C10000',{name:'上限',kind:'1',number:'16776415'});
  boundary.save('G255',{name:'末组',members:'10000'});
  check(entry(boundary.data,'G255').members==='10000' && boundary.sectors().includes(69),'maximum slot');
  await rejects(()=>boundary.save('G256',{name:'越界',members:'1'}));
  await rejects(()=>boundary.save('G1',{name:'超长',members:Array.from({length:33},(_,i)=>i+1).join(',')}));
  check(project.sectors().join()==='0,1,2,13,65','DMR directory sectors');
  const copy=Project.open(project.export());
  check(same(copy.data,project.data),'export');
  const ro=new Radio(new MockPort(original,false));
  await ro.open();
  await ro.readAll(noop);
  await rejects(()=>ro.program(copy,noop));
  await ro.close();
  port.flash[8192]^=1;
  await rejects(()=>radio.program(copy,noop));
  check(!port.writes,'stale preflight');
  port.flash[8192]^=1;
  await rejects(()=>radio.program(example(),noop));
  check(!$('#write').disabled,'write enabled');
  $('#write').click();
  check($('dialog').open && !port.writes,'confirm first');
  check($('pre').textContent.includes('背光时长  15 秒 → 30 秒'),'timeout preview');
  $('#confirm').click();
  while (busy) await delay(100);
  check(!radio && port.writes===20 && same(port.flash,copy.data) && !project.edits.size,'program');
  const broken=new MockPort(original);
  const r=new Radio(broken);
  await r.open();
  broken.corrupt=true;
  await rejects(()=>r.readAll(noop));
  broken.corrupt=false;
  await r.readAll(noop);
  broken.damage=true;
  await rejects(()=>r.program(copy,noop));
  check(broken.writes===4,'stop after failed verification');
  await r.close();
  const noisy=new MockPort(original);
  noisy.stale=new Uint8Array(4096).fill(0xf8);
  const stuck=new Radio(noisy);
  await rejects(()=>stuck.open());
  await stuck.close();
  const short=new MockPort(original);
  short.truncate=true;
  const truncated=new Radio(short);
  await truncated.open();
  let error='';
  try { await truncated.readAll(noop); } catch (e) { error=e.message; }
  check(error.includes('读取块 8') && error.includes('115/1028') && !short.writes &&
    short.frames.length===1,'short reply');
  await truncated.close();

  // Exercise maintenance: CRC-32, SHA-256, HEX/BIN guards, PTT flasher, Dumper backup ZIP, SPI codeplug extract.
  check(crc32(new TextEncoder().encode('123456789'))===0xcbf43926,'CRC-32 vector');
  check(sha256Hex(new TextEncoder().encode('abc'))==='ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad','SHA-256 vector');
  const makeApp=(len,msp=0x2000bff8,reset=0x08002841)=>{
    const b=new Uint8Array(len);
    const d=new DataView(b.buffer);
    d.setUint32(0,msp,true); d.setUint32(4,reset,true);
    for (let i=8;i<len;i++) b[i]=(i*37)&255;
    return b;
  };
  const makeHex=(base,bytes)=>{
    const rec=(addr,kind,data)=>{
      const raw=[data.length,addr>>8,addr&255,kind,...data];
      const cs=(-raw.reduce((a,b)=>a+b,0))&255;
      return ':'+[...raw,cs].map(x=>x.toString(16).padStart(2,'0').toUpperCase()).join('');
    };
    const lines=[rec(0,4,[base>>24,(base>>16)&255])];
    for (let o=0;o<bytes.length;o+=16) lines.push(rec((base+o)&0xffff,0,bytes.subarray(o,Math.min(o+16,bytes.length))));
    lines.push(rec(0,1,[]));
    return new TextEncoder().encode(lines.join('\n')+'\n');
  };
  const goodBin=makeApp(4096);
  const parsedBin=parseApplicationImage('dmuv4r-dev-app.bin',goodBin,'firmware');
  check(parsedBin.payload.length===PTT_APP_SIZE && parsedBin.stack===0x2000bff8,'parse BIN');
  const parsedHex=parseApplicationImage('restore-app.hex',makeHex(0x08002800,goodBin),'firmware');
  check(same(parsedHex.raw,goodBin),'parse HEX');
  await rejects(async()=>parseApplicationImage('mcu-rebuilt.hex',makeHex(0x08000000,goodBin),'firmware'));
  await rejects(async()=>parseApplicationImage('bad-msp.bin',makeApp(1024,0x2000c000),'firmware'));
  await rejects(async()=>parseApplicationImage('big-dumper.bin',makeApp(4096),'dumper'));

  class MockPttPort {
    constructor() { this.connects=0; this.nakOnce=true; this.erased=false; this.blocks=0; this.received=new Uint8Array(PTT_APP_SIZE); }
    async open() {
      let pending=[];
      this.readable=new ReadableStream({start:c=>{ this.rx=c; }});
      this.writable=new WritableStream({write:bytes=>{
        pending.push(...bytes);
        while (pending.length) {
          if (pending[0]===0x39) {
            if (pending.length<5) break;
            const f=pending.splice(0,5);
            if (f[3]===0x10) {
              if (this.nakOnce) { this.nakOnce=false; this.connects=0; this.rx.enqueue(Uint8Array.of(0xff)); }
              else { this.connects++; this.rx.enqueue(Uint8Array.of(0x06)); }
            } else if (f[3]===0x55) {
              check(this.connects===3,'erase requires 3 connects');
              this.erased=true; this.rx.enqueue(Uint8Array.of(0x06));
            }
          } else if (pending[0]===0x57) {
            if (pending.length<1028) break;
            const f=pending.splice(0,1028);
            check(this.erased,'block requires erase');
            const expectedOff=(this.blocks*1024)&0xffff;
            check(((f[1]<<8)|f[2])===expectedOff,'ptt offset');
            let s=0; for (let i=0;i<1027;i++) s=(s+f[i])&255;
            check(((s+0x46)&255)===f[1027],'ptt checksum');
            this.received.set(f.slice(3,1027),this.blocks*1024);
            this.blocks++;
            this.rx.enqueue(Uint8Array.of(0x06));
          } else throw Error('unexpected PTT byte '+pending[0]);
        }
      }});
    }
    async close() {}
  }
  const pttPort=new MockPttPort();
  await new PttFlasher(pttPort).flash(parsedBin.payload,noop);
  check(pttPort.erased && pttPort.blocks===246 && same(pttPort.received,parsedBin.payload),'PTT flasher');

  class MockDumperPort {
    constructor() {
      this.regions={
        1:new Uint8Array(65536).map((_,i)=>(i*13)&255),
        3:new Uint8Array(20480).map((_,i)=>(i*7)&255),
        4:new Uint8Array(512).map((_,i)=>i&255)
      };
    }
    async open() {
      let pending=[];
      this.readable=new ReadableStream({start:c=>{ this.rx=c; }});
      this.writable=new WritableStream({write:bytes=>{
        pending.push(...bytes);
        while (pending.length>=16) {
          const req=new Uint8Array(pending.splice(0,16));
          const rdv=new DataView(req.buffer);
          check(crc32(req.subarray(0,12))===rdv.getUint32(12,true),'dumper req crc');
          const off=rdv.getUint32(4,true), len=rdv.getUint16(8,true), reg=req[10];
          let payload;
          if (reg===0) {
            payload=new Uint8Array(32);
            const idv=new DataView(payload.buffer);
            idv.setUint32(0,65536,true); idv.setUint32(4,16*1024*1024,true);
            idv.setUint32(8,20480,true); idv.setUint32(12,512,true);
            idv.setUint32(16,0xef4018,true); idv.setUint32(20,0x11223344,true);
            idv.setUint32(24,0x55667788,true); idv.setUint32(28,0x99aabbcc,true);
          } else {
            payload=this.regions[reg].subarray(off,off+len);
          }
          const resp=new Uint8Array(12+payload.length+4);
          resp.set([0x44,0x4d,0x42,0x31],0);
          const pdv=new DataView(resp.buffer);
          pdv.setUint32(4,off,true); pdv.setUint16(8,payload.length,true);
          resp[10]=reg; resp[11]=0;
          resp.set(payload,12);
          pdv.setUint32(12+payload.length,crc32(resp.subarray(0,12+payload.length)),true);
          this.rx.enqueue(resp);
        }
      }});
    }
    async close() {}
  }
  const dumpPort=new MockDumperPort();
  const backup=await runDumperBackup(new DumperClient(dumpPort),[1,3,4],noop,()=>false);
  check(backup.info.jedec==='ef4018' && backup.files.length===3,'dumper backup');
  check(backup.manifest.files['at32-user-data.bin'].sha256===sha256Hex(dumpPort.regions[4]),'backup manifest sha256');
  check(backup.zip[0]===0x50 && backup.zip[1]===0x4b && backup.zip[2]===0x03 && backup.zip[3]===0x04,'valid zip magic');

  const fakeSpi=new Uint8Array(0x0cb000).fill(0xff);
  fakeSpi.fill(0x9a,0,0x2000); // protected calibration
  fakeSpi.set(original.subarray(0,SECTOR),0x002000);
  fakeSpi.set(original.subarray(SECTOR,13*SECTOR),0x004000);
  fakeSpi.set(original.subarray(13*SECTOR,65*SECTOR),0x05e000);
  fakeSpi.set(original.subarray(65*SECTOR,70*SECTOR),0x0c6000);
  fakeSpi.set(original.subarray(70*SECTOR,102*SECTOR),0x01e000);
  check(same(extractCodeplugFromSpiNor(fakeSpi),original),'safe spi codeplug extract');

  // Exercise Zone editing, serial write (0x93) and readback verification.
  const zport=new MockPort(port.flash);
  const zradio=new Radio(zport);
  await zradio.open();
  check(zradio.version===3,'v3 radio version');
  const zproj=await zradio.readAll(noop);
  check(zproj.data.length===ZONE_SIZE && entry(zproj.data,'Z1')?.name==='常用中继','zone read');
  zproj.save('Z3',{name:'测试区',members:'1,3,5'});
  check(zproj.sectors().includes(70) && entry(zproj.data,'Z3').members==='1,3,5','zone save');
  const zraw=entryBytes(zproj.data,'Z3');
  check(view(zraw).getUint16(0,true)===0 && view(zraw).getUint16(2,true)===0 &&
    view(zraw).getUint16(20,true)===0 && view(zraw).getUint16(22,true)===2 && view(zraw).getUint16(24,true)===4,'zone binary format');
  await zradio.program(zproj,noop);
  check(entry(zport.flash,'Z3')?.name==='测试区' && entry(zport.flash,'Z3')?.members==='1,3,5','zone written to radio');
  await zradio.close();

  $('[data-page=zones]').click();
  check(!$('#directory').hidden && $('#directoryTitle').textContent.includes('区域'),'zones page visible');
  $('#createEntry').click();
  $('form').elements.name.value='新分区';
  [...$('#members').querySelectorAll('input')].slice(0,2).forEach(cb=>{ cb.checked=true; });
  $('form').requestSubmit();
  check(entry(project.data,'Z3')?.name==='新分区' && entry(project.data,'Z3')?.members==='1,2','zone UI create');
  $('#undo').click();
  check(entry(project.data,'Z3')===null,'zone UI revert');

  $('[data-page=maintenance]').click();
  check(!$('#maintenance').hidden && $('#editor').hidden,'maintenance page visible');
  const keepVirtualClock=setInterval(()=>{},10);
  try { await testHF(); } finally { clearInterval(keepVirtualClock); }
  maintState.customFirmware=parsedBin;
  renderMaintenance();
  check($('#flashFirmware').disabled,'disclaimer required before flash');
  $('#maintAck').click();
  check(!$('#flashFirmware').disabled,'disclaimer unlocks flash');

  // Exercise bilingual Chinese / English toggle across tabs and maintenance view.
  $('#langToggle').click();
  check(LANG==='en' && document.documentElement.lang==='en' && $('#langToggle').textContent==='中文','switch to English');
  check($('[data-page=zones]').textContent==='Zones' &&
    $('[data-page=maintenance]').textContent==='Firmware & Backup' &&
    $('#maintenance').textContent.includes('Disclaimer & Flash Protection Boundaries') &&
    $('#hfVersions').textContent==='Read current firmware versions' &&
    $('#hfBackup').textContent==='Back up baseband' && $('#flashFirmware').textContent==='Step 3: Flash / Restore Firmware','English maintenance UI');
  $('[data-page=channels]').click();
  check($('th[data-i18n="th.power"]').textContent==='Power' && $('#write').textContent==='Write to Radio','English channels UI');
  $('#langToggle').click();
  check(LANG==='zh' && document.documentElement.lang==='zh-CN' && $('#langToggle').textContent==='English','switch back to Chinese');

  const restored=await testDefaults();
  return btoa(String.fromCharCode(...port.flash.slice(0,0x204),...record(port.flash,2),
    ...entryBytes(port.flash,'C3'),...entryBytes(port.flash,'G2'),...ysfRecord,...dvRecords,
    ...restored.slice(0,SECTOR+4*48),...entryBytes(restored,'C1'),...entryBytes(restored,'G1'),...entryBytes(restored,'Z1')));
}
tests().then(profile=>document.body.textContent='PASS Web CPS · UI, FM, DMR, YSF, NXDN, P25, D-STAR, M17, MDC, APRS, CRC, serial, defaults, write guards, readback, maintenance, HF6853 '+(hfFixtures.HF_STOCK?'with factory fixture':'guards')+'\nPROFILE '+profile)
  .catch(e=>document.body.textContent='FAIL '+e.stack+' '+$('#notice').textContent);

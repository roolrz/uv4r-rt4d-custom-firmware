'use strict';
const delay = ms => new Promise(resolve=>setTimeout(resolve,ms));
const sum8 = bytes => bytes.reduce((a,b)=>(a+b)&255,0);

// Project sector -> physical NOR sector, write command and relative block.
function part(i) {
  check(Number.isInteger(i) && i>=0 && i<102,t('扇区越界','Sector out of range'));
  if (!i) return [2,0x90,0];
  if (i<13) return [i+3,0x91,(i-1)*4];
  if (i<65) return [0x5e+i-13,0x94,(i-13)*4];
  if (i<70) return [0xc6+i-65,0x95,(i-65)*4];
  return [0x1e+i-70,0x93,(i-70)*4];
}
class Radio {
  constructor(port) { this.port=port; }
  async open() {
    await this.port.open({baudRate:115200,bufferSize:8192});
    this.reader=this.port.readable.getReader();
    this.writer=this.port.writable.getWriter();
    await this.waitIdle();
    await this.handshake();
  }
  async handshake() {
    await this.send([0x34,0,0,0x10]);
    await this.ack(t('CPS 握手','CPS handshake'));
    await this.send([0x34,0x55,0x56,0x11]);
    const info=await this.receive(7,t('版本检查','Version check'));
    check(same(info.slice(0,4),Uint8Array.of(85,86,52,82)) && [1,2,3].includes(info[4]) &&
      info[5]<=1 && sum8(info.slice(0,6))===info[6],t('固件未通过 Web CPS 版本检查','Firmware failed Web CPS version check'));
    this.version=info[4];
    this.writable=info[5]===1;
    this.ready=true;
  }
  async waitIdle() {
    // Keep the last read pending for the ACK. Cancelling a Web Serial
    // reader here would discard the first reply or close the stream.
    const until=performance.now()+700;
    let total=0;
    while (total<4096 && performance.now()<until) {
      this.pending=this.reader.read();
      const result=await Promise.race([this.pending,delay(100)]);
      if (!result) return;
      this.pending=null;
      check(!result.done,t('握手前串口已断开','Serial port disconnected before handshake'));
      total+=result.value.length;
    }
    throw Error(t('握手前串口持续收到数据。确认电台显示「等待连接」，若仍异常请重连编程线。','Continuous serial traffic before handshake. Confirm the radio shows "Waiting" or reconnect the cable.'));
  }
  async close() {
    try {
      if (this.ready) await this.send([0x34,0,0,0xee]);
    } finally {
      this.ready=false;
      await this.reader?.cancel().catch(()=>{});
      this.reader?.releaseLock();
      this.writer?.releaseLock();
      await this.port.close();
    }
  }
  async send(bytes) {
    const frame=Uint8Array.of(...bytes,sum8(bytes));
    // Let the radio UI drain the UART ring during a block transfer.
    for (let i=0;i<frame.length;i+=512) {
      await this.writer.write(frame.slice(i,i+512));
      if (i+512<frame.length) await delay(55);
    }
  }
  async receive(size,stage,readBlock) {
    const data=new Uint8Array(size);
    let timer,retries=0;
    try {
      for (let n=0;n<size;) {
        const read=this.pending || this.reader.read();
        const timeout=new Promise(resolve=>{
          timer=setTimeout(resolve,n?1000:readBlock===undefined?3500:800);
        });
        const result=await Promise.race([read,timeout]);
        clearTimeout(timer);
        // Retain the pending read. Retry only a completely silent NOR read,
        // never a partial reply, a control request or a write.
        if (!result && n===0 && readBlock!==undefined && retries<4) {
          this.pending=read;
          retries++;
          await this.send([0x52,readBlock>>8,readBlock&255]);
          continue;
        }
        this.pending=null;
        check(result && !result.done,t(stage+'超时或断开，收到 '+n+'/'+size+' 字节。'+
          (n?'请检查固件版本与编程线。':'请在电台上进入「设置 → 电脑写频」。'),
          stage+' timed out or disconnected ('+n+'/'+size+' bytes). '+
          (n?'Check firmware version and cable.':'Open Settings → PC programming on the radio.')));
        const {value}=result;
        check(n+value.length<=size,t(stage+'收到额外数据，请重新连接',stage+' received extra bytes; please reconnect'));
        data.set(value,n);
        n+=value.length;
        check(data[0]!==0x4a,t('电台拒绝请求，请确认已安装支持 Web CPS 的固件','Radio rejected request; install Web CPS compatible firmware'));
      }
      return data;
    } finally { clearTimeout(timer); }
  }
  async ack(stage=t('写入确认','Write ACK')) {
    const byte=(await this.receive(1,stage))[0];
    check(byte===6,t(stage+'失败，收到 0x',''+stage+' failed, received 0x')+byte.toString(16).padStart(2,'0'));
  }
  async readSector(i) {
    const result=new Uint8Array(SECTOR);
    for (let j=0;j<4;j++) {
      const block=part(i)[0]*4+j;
      await this.send([0x52,block>>8,block&255]);
      const frame=await this.receive(1028,t('读取块 '+block,'Read block '+block),block);
      check(frame[0]===0x52 && frame[1]*256+frame[2]===block &&
        sum8(frame.subarray(0,1027))===frame[1027],t('读取块 '+block+' 地址或校验错误','Block '+block+' address or checksum mismatch'));
      result.set(frame.subarray(3,1027),j*1024);
    }
    return result;
  }
  async readSnapshot(report) {
    this.snapshot=null;
    check(this.ready,t('请连接电台','Please connect to the radio'));
    const data=new Uint8Array(this.version===3?ZONE_SIZE:this.version===2?FULL_SIZE:SIZE);
    for (let i=0;i<data.length/SECTOR;i++) {
      report(t('读取数据','Reading data'),i+1,data.length/SECTOR);
      data.set(await this.readSector(i),i*SECTOR);
    }
    this.snapshot=data;
    return data;
  }
  async readAll(report) {
    return new Project((await this.readSnapshot(report)).slice());
  }
  async program(project,report) {
    check(this.ready && this.writable && !project.demo && this.snapshot &&
      same(this.snapshot,project.base),t('请先读取同一台电台的写频数据','Read the same radio before writing'));
    checkPackets(project);
    validateDirectory(project);
    await this.#writeSectors(project.data,report);
  }
  async programDefaults(report) {
    check(this.ready && this.writable && this.snapshot,t('请先读取可写电台','Read a writable radio first'));
    const data=defaultCodeplug(this.snapshot);
    await this.#writeSectors(data,report,true);
    return new Project(data);
  }
  async #writeSectors(target,report,fullCheck=false) {
    const list=changedSectors(this.snapshot,target).sort((a,b)=>(b>=13)-(a>=13));
    // A reset also promises that previously empty slots remain empty.
    const verify=fullCheck?Array.from({length:target.length/SECTOR},(_,i)=>i):list;
    for (const [n,i] of verify.entries()) {
      report(t('写前比对','Pre-write verify'),n+1,verify.length);
      check(same(await this.readSector(i),sector(this.snapshot,i)),t('电台数据已变化，已停止写入，请重新读取','Radio data changed; write aborted, please re-read'));
    }
    for (const [n,i] of list.entries()) {
      const data=sector(target,i);
      report(t('写入扇区','Writing sector'),n+1,list.length);
      const [physical,command,first]=part(i);
      const crc=crc16(data,65535^physical);
      await this.send([0x34,crc>>8,crc&255,0x12]);
      await this.ack();
      this.started=true;
      for (let j=0;j<4;j++) {
        const block=first+j;
        await this.send([command,0,block,...data.slice(1024*j,1024*(j+1))]);
        await this.ack();
      }
      report(t('回读校验','Readback verify'),n+1,list.length);
      check(same(await this.readSector(i),data),t('扇区 '+i+' 回读不一致','Sector '+i+' readback mismatch'));
    }
    this.snapshot=null;
  }
}

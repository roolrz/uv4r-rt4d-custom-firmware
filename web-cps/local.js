'use strict';
// Loaded only by local.py. Reuse the same frame encoder, validation and write review.
class LocalRadio extends Radio {
  constructor(path) {
    super(null);
    this.path=path;
    this.adapter=path;
    this.session=crypto.randomUUID();
  }
  async open() {
    await this.handshake();
  }
  async send(bytes) {
    const response=await fetch('frame',{
      method:'POST',headers:{'X-CPS-Session':this.session,'X-CPS-Port':encodeURIComponent(this.path)},
      body:Uint8Array.of(...bytes,sum8(bytes)),keepalive:bytes[3]===0xee && bytes.length===4
    });
    if (!response.ok) throw Error(await response.text());
    this.reply=new Uint8Array(await response.arrayBuffer());
  }
  async receive(size,stage) {
    check(this.reply.length===size,t(stage+'回复长度错误',stage+' reply length mismatch'));
    return this.reply;
  }
  async close() {
    this.ready=false;
    await this.send([0x34,0,0,0xee]);
  }
}

class LocalPttFlasher {
  constructor(path) {
    this.path=path;
    this.session=crypto.randomUUID();
  }
  async post(endpoint, body=new Uint8Array(0)) {
    const response=await fetch(endpoint,{
      method:'POST',
      headers:{'X-CPS-Session':this.session,'X-CPS-Port':encodeURIComponent(this.path)},
      body
    });
    if (!response.ok) throw Error(await response.text());
    return new Uint8Array(await response.arrayBuffer());
  }
  async flash(payload, report) {
    check(payload.length===PTT_APP_SIZE,t('PTT 镜像必须为 246 KiB','PTT image must be exactly 246 KiB'));
    report(t('PTT 握手（本机串口，异常时自动重连 PL2303）','PTT handshake (local serial, auto-recovers PL2303)'),1,3);
    await this.post('ptt-open');
    try {
      report(t('正在擦除应用区 0x08002800–0x0803FFFF（最多约 45 秒）','Erasing application Flash 0x08002800–0x0803FFFF (up to 45 s)'),0,PTT_BLOCK_COUNT);
      await this.post('ptt-erase');
      for (let i=0;i<PTT_BLOCK_COUNT;i++) {
        await this.post('ptt-block',pttBlockFrame(payload,i*PTT_BLOCK_SIZE));
        report(t('写入应用块','Writing block'),i+1,PTT_BLOCK_COUNT);
      }
    } finally {
      await this.post('ptt-close').catch(()=>{});
    }
  }
}

class LocalDumperClient {
  constructor(path) {
    this.path=path;
    this.session=crypto.randomUUID();
  }
  async post(endpoint, body=new Uint8Array(0)) {
    const response=await fetch(endpoint,{
      method:'POST',
      headers:{'X-CPS-Session':this.session,'X-CPS-Port':encodeURIComponent(this.path)},
      body
    });
    if (!response.ok) throw Error(await response.text());
    return new Uint8Array(await response.arrayBuffer());
  }
  async open() { await this.post('dumper-open'); }
  async close() { await this.post('dumper-close').catch(()=>{}); }
  async request(region, offset=0, size=0) {
    return await this.post('dumper-req',buildDumperRequest(region,offset,size));
  }
}

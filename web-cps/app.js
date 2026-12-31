'use strict';
const $ = s => document.querySelector(s);
const localPort=typeof LocalRadio!=='undefined';
const tabs = document.querySelectorAll('nav>button');
const pl2303={usbVendorId:0x067b,usbProductId:0x2303};
function adapterName(info) {
  const {usbVendorId:vid,usbProductId:pid}=info;
  if (vid===pl2303.usbVendorId && pid===pl2303.usbProductId) return 'PL2303';
  if (vid===0x1a86 && pid===0x7523) return 'WCH CH340';
  if (vid===undefined || pid===undefined) return t('串口','Serial');
  return [vid,pid].map(x=>x.toString(16).padStart(4,'0')).join(':');
}
function example() {
  const data=new Uint8Array(ZONE_SIZE).fill(255);
  view(data).setUint16(12,0xabcd,true);
  update(data,'settings',{dmr:'1234567',light:'3',sql:'4',backlight:'1',lightTime:'3',autoLock:'0',contrast:'8',
    fmMic:'15',fmSpeaker:'55',glitch:'6',dmrSql:'4'});
  putEntry(data,'C1',{name:'本地通话组',number:'9',kind:'1'});
  putEntry(data,'C2',{name:'全国通话组',number:'460',kind:'1'});
  putEntry(data,'G1',{name:'常用组',members:'1,2'});
  const rows=[
    ['本地中继','FM','439.50000','434.50000',{tt:'88.5',power:'1'}],
    ['MMDVM','DMR','438.50000'],['U 段直频','FM','438.00000'],
    ['数字中继','DMR','439.62500','434.62500',{slot:'2',power:'1'}],
    ['V 段直频','FM','145.50000'],['APRS 监听','APRS','144.64000',undefined,{listen:'1',aprs:'4'}],
    ['数字直频','DMR','438.25000'],['备用信道','FM','433.50000']
  ];
  rows.forEach(([name,mode,rx,tx=rx,opts],i)=>update(data,i+1,{...defaults(mode),name,rx,tx,listen:'0',...opts}));
  putEntry(data,'Z1',{name:'常用中继',members:'1,2,4'});
  putEntry(data,'Z2',{name:'直频与数据',members:'3,5,6,7,8'});
  return new Project(data,true);
}
let project=example(), page='channels', key=1, radio=null, pending=false, busy=false;
const introText=()=>t('示例项目仅供预览。电台进入「设置 → 电脑写频」后可连接读取。没有可用码表时，选择「默认写频配置」。','Preview only. Open Settings → PC programming, then Connect & Read. Use Default Codeplug to recover a missing or damaged configuration.');
function notice(text,bad=false) {
  $('#notice').textContent=text;
  $('#notice').classList.toggle('bad',bad);
}
function report(label,n,total) { notice(label+'  ·  '+n+' / '+total+t('　请保持连接','  Keep cable connected')); }
function status() {
  editingStatus();
  const online=radio?.ready;
  $('#state').textContent=online?radio.adapter+(radio.writable?t(' · 可写',' · Writable'):t(' · 只读',' · Read-only')):t('未连接','Disconnected');
  $('#state').classList.toggle('online',!!online);
  $('#close').hidden=!online;
  $('#adapter').hidden=$('#refreshPorts').hidden=!!online || !localPort;
  $('#read').disabled=localPort && !online && !$('#adapter').value;
  $('#read').textContent=online?t('重新读取','Re-read'):localPort?t('读取本机串口','Read Local Port'):t('连接并读取','Connect & Read');
  $('#write').disabled=busy || draftsByItem.size || !online || !radio.writable || project.demo ||
    (!pending && !project.edits.size) || !radio.snapshot || !same(radio.snapshot,project.base);
  $('#download').disabled=!!draftsByItem.size;
  $('#source').textContent=(project.demo?t('示例项目 · 禁止写入','Sample Project · Write Disabled'):t('DM-UV4R · 本地项目','DM-UV4R · Local Project'))+'　/　Web CPS v'+(hasZones(project.data)?'3':hasDirectory(project.data)?t('2 · 区域不可用','2 · Zones unavailable'):t('1 · 通讯录不可用','1 · Directory unavailable'));
  $('#changes').textContent=(pending?t('切换时自动保存到项目　·　','Auto-save on navigation  ·  '):'')+t(project.edits.size+' 项修改　/　'+project.sectors().length+' 个扇区',project.edits.size+' edit(s)  /  '+project.sectors().length+' sector(s)');
}
const labels={};
const options={};
// Match stock_timeout_ms() on the radio. The stored byte is an index.
function timeoutChoices(off) {
  return Array.from({length:64},(_,i)=>{
    if (!i) return off;
    const seconds=i<=3?5*i:15*(i-2);
    return [seconds>=60?Math.floor(seconds/60)+t(' 分','m'):'',seconds%60?seconds%60+t(' 秒','s'):''].filter(Boolean).join(' ');
  });
}
function refreshI18nTables() {
  kinds.splice(0,3,t('单呼','Private'),t('组呼','Group'),t('全呼','All Call'));
  Object.assign(labels,{
    ran:'RAN · 0–63',nac:t('NAC · 三位十六进制','NAC · 3 hex digits'),can:'CAN · 0–15',
    radioId:t('本机 ID · 十进制','Radio ID · decimal'),targetId:t('目的 ID · 十进制','Destination ID · decimal'),
    individual:t('呼叫类型','Call type'),myCall:t('本机呼号 MY','MY callsign'),urCall:t('目的呼号 UR','UR callsign'),
    ysfCall:t('YSF 本机呼号 · 发射必填','YSF Callsign · Required for TX'),
    rxDgid:t('接收 DG-ID · 00 全收','RX DG-ID · 00 accepts all'),
    txDgid:t('发射 DG-ID','TX DG-ID'),
    kind:t('呼叫类型','Call Type'),number:t('DMR ID / TG','DMR ID / TG'),members:t('组呼成员编号','Group Members'),
    signal:t('信令','Signaling'),aprsMode:t('APRS 工作模式','APRS Mode'),aprs:'APRS',
    via1:t('第一跳 · 可留空直发','Hop 1 · Blank for Direct'),via2:t('第二跳 · 可选','Hop 2 · Optional'),
    compactPower:t('机身功率记录','On-radio Power Log'),userPower:t('全局用户功率','Global User Power'),
    mdcEnabled:'MDC1200',name:t('信道名','Channel Name'),rx:t('接收频率 · MHz','RX Frequency · MHz'),
    tx:t('发射频率 · MHz','TX Frequency · MHz'),power:t('功率','Power'),txTimeout:t('发射限时','TX timeout'),listen:t('收发方式','TX Permission'),
    skip:t('扫描','Scan'),narrow:t('带宽','Bandwidth'),rt:t('接收亚音','RX Tone'),tt:t('发射亚音','TX Tone'),
    color:t('色码 · 0–15','Color Code · 0–15'),slot:t('时隙','Time Slot'),
    contact:t('联系人序号 · 从 1 起','Contact Index · 1-based'),group:t('接收组 · 0 关闭','RX Group · 0 Off'),
    id:t('信道 ID · 留空沿用设备 ID','Channel Radio ID · Blank = Device ID'),dmr:t('本机 DMR ID','Device DMR ID'),
    sql:t('模拟静噪等级','FM Squelch Level'),backlight:t('背光开关','Backlight'),light:t('背光亮度','Backlight Brightness'),
    autoLock:t('自动锁键','Auto Key Lock'),lightTime:t('背光时长','Backlight Timeout'),contrast:t('屏幕对比度','LCD Contrast'),
    fmMic:t('麦克风增益','Mic Gain'),fmSpeaker:t('扬声器增益','Speaker Gain'),glitch:t('邻道抑制门限','Glitch Threshold'),
    dmrSql:t('数字静噪等级','DMR Squelch Level'),mdc:t('MDC1200 ID · 十六进制','MDC1200 ID · Hex'),
    call:t('APRS 本机呼号','APRS Local Callsign'),target:t('目标呼号','Target Callsign'),
    position:t('位置与符号','Position & Symbol'),text:t('短消息 · 最多 67 字符','Message · Max 67 ASCII chars'),
    mode:t('信道制式','Channel Mode')
  });
  for (const [name,[,max]] of Object.entries(deviceBytes))
    options[name]=Array.from({length:max+1},(_,i)=>String(i));
  Object.assign(options,{
    kind:kinds,
    signal:[t('无','None'),'MDC1200'],
    aprsMode:{2:t('按 PTT 发位置','Send Position on PTT'),3:t('按 PTT 发短信','Send Message on PTT'),4:t('仅接收','RX Only')},
    aprs:{0:t('关闭','Off'),2:t('APRS 位置','APRS Pos'),3:t('APRS 短信','APRS Msg'),4:t('APRS 监听','APRS RX')},
    compactPower:[t('保留记录','Keep Log'),t('整理并保留当前功率','Compact & Keep Current Power')],
    mdcEnabled:[t('关闭','Off'),t('开启','On')],
    power:[t('低','Low'),t('高','High'),t('超低','Ultra-Low'),t('跟随全局','Follow Global')],
    userPower:[t('低','Low'),t('高','High'),t('超低','Ultra-Low')],
    listen:[t('收发','TX/RX'),t('只收','RX Only')],
    skip:[t('参与','Include'),t('跳过','Skip')],
    narrow:[t('宽带','Wide'),t('窄带','Narrow')],
    slot:{1:'TS 1',2:'TS 2'},
    individual:[t('组呼','Group'),t('个呼','Private')],
    mode:{APRS:'APRS',NXDN:'NXDN 4800',P25:'P25 Phase 1',DSTAR:'D-STAR DV',M17:'M17 · Codec 2',FM:t('模拟 FM','Analog FM'),DMR:t('数字 DMR','Digital DMR'),YSF:t('数字 YSF · DN','Digital YSF · DN')},
    backlight:[t('关闭','Off'),t('开启','On')],
    light:[t('0 · 熄灭','0 · Off'),t('1 · 最暗','1 · Dim'), '2', '3', t('4 · 最亮','4 · Bright')],
    txTimeout:timeoutChoices(t('关闭','Off')),
    lightTime:timeoutChoices(t('常亮','Always On')),
    autoLock:timeoutChoices(t('关闭','Off'))
  });
  options.sql[0]=t('0 · 静噪常开','0 · Open');
}
refreshI18nTables();
function field(k,value,parent=$('#inputs')) {
  const label=document.createElement('label'), choices=options[k];
  label.textContent=k==='name' && directoryPage()?(page==='contacts'?t('联系人名称','Contact Name'):page==='groups'?t('接收组名称','RX Group Name'):t('区域名称','Zone Name')):labels[k];
  label.classList.toggle('wide',['name','position','text','mdc','dmr','id','ysfCall','signal','aprsMode'].includes(k));
  const el=document.createElement(choices?'select':'input');
  if (choices) for (const [v,title] of Object.entries(choices)) el.add(new Option(title,v));
  if (k==='power' && !powerMap(project.data)) el.options.length=2;
  if (Object.hasOwn(deviceBytes,k) && !Object.hasOwn(choices,value))
    el.add(new Option(t('保留原值 · ','Keep original · ')+value,value));
  el.name=k;
  el.value=value;
  el.placeholder=({via1:t('直发留空','Blank for direct'),via2:t('可选','Optional'),position:'3112.00N/12130.00E-',rt:t('无','None'),tt:t('无','None'),call:'CALL-7'})[k]||'';
  label.append(el);
  parent.append(label);
  return el;
}
function group(title,parent=$('#inputs')) {
  const h=document.createElement('h3');
  h.className='wide';
  h.textContent=title;
  parent.append(h);
}
function encodeSignaling(data) {
  if (data.mode==='APRS') {
    data.aprs=data.aprsMode;
    delete data.aprsMode;
  } else if ('signal' in data) {
    data.mdcEnabled=data.signal;
    data.aprs='0';
    delete data.signal;
  }
}
function signalEditor(data) {
  const packet=data.mode==='APRS';
  const operation=packet?field('aprsMode',data.aprs):field('signal',data.mdcEnabled);
  if (packet) operation.prepend(operation.querySelector('[value="4"]'));
  const box=document.createElement('div'), summary=document.createElement('div'), link=document.createElement('button');
  box.className='wide signal-info';
  link.type='button';
  link.textContent=t('应用信道并设置通信参数 →','Apply Channel & Edit Packet Settings →');
  link.onclick=()=>{
    if (!$('form').reportValidity()) return;
    $('form').requestSubmit();
    if (!$('#error').textContent) $(packet?'[data-page=packet]':'[data-page=mdc]').click();
  };
  box.append(summary,link);
  $('#inputs').append(box);
  function describeSignal() {
    const p=fields(project.data,'packet');
    const selected=operation.value;
    const issue=packetIssue({aprs:selected,listen:$('form').elements.listen.value},p);
    box.hidden=selected==='0';
    box.classList.toggle('warning',!!issue);
    summary.textContent=issue || ({
      1:$('form').elements.listen.value==='1'?t('只收信道，仅接收 MDC1200 ID','RX-only channel. Receives MDC1200 IDs only.'):p?.mdc && p.mdc!=='0000'?t('本机 ID '+p.mdc+' · 发话前发送 ID','Local ID '+p.mdc+' · Sent before voice'):t('未设 ID，仅接收 MDC','No ID set; MDC RX only'),
      2:(p?.call||'')+' · '+(p?.position||'')+t(' · 按住 PTT 发送一次',' · Hold PTT to send once'),
      3:(p?.call||'')+' → '+(p?.target||'')+' · '+(p?.text||''),
      4:t('接收位置和短信，PTT 禁发。按绿键进入「APRS → 接收记录」。','Receives positions & messages; PTT disabled. Press the green key and choose APRS → Received.')
    })[selected] || '';
  }
  operation.onchange=$('form').elements.listen.onchange=describeSignal;
  describeSignal();
}

function coordinate(value,lat) {
  const number=Number(value);
  check(/^[+-]?(?:\d+(?:\.\d*)?|\.\d+)$/.test(value.trim()) && Number.isFinite(number) && Math.abs(number)<=(lat?90:180),t('请检查纬度和经度范围','Check latitude/longitude range'));
  const units=Math.round(Math.abs(number)*6000);
  return String(Math.floor(units/6000)).padStart(lat?2:3,'0')+
    ((units%6000)/100).toFixed(2).padStart(5,'0')+(lat?(number<0?'S':'N'):(number<0?'W':'E'));
}
function convertedPosition(box,current) {
  const table=current[8]||'/', symbol=current[18]||'-';
  return coordinate(box.children[0].value,true)+table+coordinate(box.children[1].value,false)+symbol;
}
function section(title) {
  const el=document.createElement('div');
  el.className='packet-group';
  $('#inputs').append(el);
  group(title,el);
  return el;
}
function deviceEditor(c) {
  function card(title,names,description) {
    const box=section(title);
    for (const name of names) if (name in c) field(name,c[name],box);
    const tip=document.createElement('p');
    tip.className='wide';
    tip.textContent=description;
    box.append(tip);
    return box;
  }
  card(t('本机与功率','Device & Power'),['dmr','userPower','compactPower'],
    'userPower' in c?t('信道独立 ID 优先。全局功率仅影响跟随信道，机身还可保存 '+powerMap(project.data).remaining+' 次功率设置。','Per-channel ID overrides Device ID. Global power applies to Follow Global channels; '+powerMap(project.data).remaining+' on-radio log slots remaining.'):t('功率扩展区未知或校验失败，已锁定。','Power extension region is unknown or failed CRC; locked.'));
  const display=card(t('屏幕与按键','Display & Keys'),['backlight','light','lightTime','contrast','autoLock'],'');
  const refresh=()=>{
    const get=name=>display.querySelector('[name='+name+']');
    const off=get('backlight').value==='0'||get('light').value==='0';
    display.querySelector('p').textContent=(off?t('当前背光不亮，开启背光并选择非零亮度才能点亮。','Backlight is off; enable backlight and choose non-zero brightness. '):'')+
      (get('autoLock').value==='0'?t('长按 * 键可手动锁键和解锁。','Long-press * to lock or unlock keys manually.'):t('自动锁键后，长按 * 键解锁。','Long-press * to unlock after auto-lock.'));
  };
  display.onchange=refresh;
  refresh();
  card(t('FM 模拟','Analog FM'),['sql','glitch','fmMic','fmSpeaker'],
    t('静噪等级越高，弱信号越难打开静噪。增益为机内档位，建议小幅调整。','Higher squelch requires stronger signals. Adjust mic/speaker gain in small steps.'));
  card(t('DMR 数字','Digital DMR'),['dmrSql'],t('数字静噪独立于模拟静噪。色码、时隙和呼叫目标在信道管理中设置。','DMR squelch is independent of FM squelch. Configure color code, slot, and contacts per channel.'));
}
function profileEditor(c) {
  const identity=section(t('APRS  ·  本机与转发路径','APRS  ·  Identity & Digipeater Path'));
  field('call',c.call,identity);
  if ('via1' in c) {
    field('via1',c.via1,identity);
    field('via2',c.via2,identity);
  } else group(t('路径区受保护，APRS 发射不可用','Path region protected; APRS TX unavailable'),identity);
  const location=section(t('位置包  ·  使用十进制度或直接填写报文','Position  ·  Convert Decimal Degrees or Enter APRS String'));
  const position=field('position',c.position,location);
  const box=document.createElement('div');
  box.className='wide coords';
  box.innerHTML='<input aria-label="'+t('纬度','Latitude')+'" placeholder="'+t('纬度，南为负','Latitude (S negative)')+'"><input aria-label="'+t('经度','Longitude')+'" placeholder="'+t('经度，西为负','Longitude (W negative)')+'"><button type="button">'+t('转换坐标','Convert')+'</button>';
  position.parentNode.before(box);
  position.oninput=()=>{ box.children[0].value=box.children[1].value=''; };
  box.lastChild.onclick=()=>{
    try {
      position.value=convertedPosition(box,position.value);
      position.dispatchEvent(new Event('input',{bubbles:true}));
      $('#error').textContent='';
    } catch (err) { $('#error').textContent=err.message; }
  };
  const message=section(t('短信  ·  按 PTT 发送给指定呼号','Message  ·  Sent to Target Callsign on PTT'));
  field('target',c.target,message);
  field('text',c.text,message);
}
function mdcEditor(c) {
  const mdc=section(t('MDC1200  ·  0000 仅接收','MDC1200  ·  0000 = RX Only'));
  field('mdc',c.mdc,mdc);
}
function relatedChannels() {
  group(t('关联信道  ·  点击返回信道','Linked Channels  ·  Click to Jump'));
  const modes=channelModes(project.data), bits=mdcMap(project.data);
  const links=document.createElement('div');
  links.className='wide channels';
  for (let i=0;i<CAPACITY;i++) {
    const mode=signalMode(bits,modes,i);
    if (page==='mdc'?mode!==1:mode<2) continue;
    const channelInfo=channel(record(project.data,i+1));
    if (channelInfo?.mode!=='FM') continue;
    const button=document.createElement('button');
    button.type='button';
    button.textContent=String(i+1).padStart(4,'0')+' '+channelInfo.name+' · '+(options.aprs[mode]||'MDC');
    button.onclick=()=>{
      if (pending) {
        if (!confirm(t('应用当前通信参数到项目并返回信道？','Apply packet parameters and return to channel?'))) return;
        $('form').requestSubmit();
        if ($('#error').textContent) return;
      }
      selected=i+1;
      $('#filter').value=$('#search').value='';
      tabs[0].click();
      $('tr.selected')?.scrollIntoView({block:'nearest'});
    };
    links.append(button);
  }
  if (!links.childElementCount) links.textContent=page==='packet'?
    t('还没有关联信道。到信道管理将「信道制式」设为「APRS」。','No linked channels yet. Select APRS in Channels.'):t('还没有关联信道。到信道管理选择 FM 信道，设置「信令」。','No linked channels yet. Select an FM channel and set Signaling.');
  $('#inputs').append(links);
}
const directoryPage=()=>page==='contacts'||page==='groups'||page==='zones';
const directoryType=()=>page==='contacts'?'C':page==='groups'?'G':'Z';
const directorySupported=()=>page==='zones'?hasZones(project.data):hasDirectory(project.data);
const entries=()=>directorySupported()?directoryList(project.data,directoryType()):[];
function directoryTable() {
  const all=entries(), contacts=page==='contacts', zones=page==='zones', filter=$('#kindFilter'), root=$('#entries');
  const query=$('#find').value.trim().toLowerCase();
  filter.hidden=!contacts;
  $('#directoryTitle').textContent=(contacts?t('数字联系人','Contacts'):zones?t('区域','Zones'):t('接收组','RX Groups'))+' · '+all.length;
  $('#createEntry').disabled=!directorySupported() || all.length>=limits[directoryType()];
  root.replaceChildren();
  const table=document.createElement('table');
  const body=document.createElement('tbody');
  for (const c of all) {
    if ((contacts && filter.value && filter.value!==c.kind) || !entryLabel(c).toLowerCase().includes(query)) continue;
    const k=directoryType()+c.i, row=body.insertRow();
    row.classList.toggle('selected',key===k);
    row.classList.toggle('modified',project.edits.has(k));
    row.insertCell().textContent='#'+c.i;
    row.insertCell().textContent=c.name||t('未命名','Unnamed');
    row.insertCell().textContent=c.locked?t('锁定','Locked'):contacts?kinds[c.kind]:zones?t('信道成员','Channels'):t('组呼成员','Members');
    row.insertCell().textContent=c.locked?'—':contacts?c.number:c.members.split(',').filter(Boolean).length+(zones?' / 250':' / 32');
    row.tabIndex=0;
    row.onclick=()=>{ if (canLeave()) { key=k; render(); } };
    row.onkeydown=e=>{ if (e.key==='Enter') row.click(); };
  }
  table.append(body);
  if (body.rows.length) root.append(table);
  else root.textContent=all.length?t('没有匹配的条目','No matching entries'):t('暂无数据','No entries');
}
$('#find').oninput=$('#kindFilter').onchange=directoryTable;
$('#createEntry').onclick=()=>{
  if (!finishEditing()) return;
  const used=new Set(entries().map(c=>c.i));
  let i=1;
  while (used.has(i)) i++;
  key=directoryType()+i;
  $('#find').value=$('#kindFilter').value='';
  render();
  $('form').elements.name.focus();
};
$('#deleteEntry').onclick=()=>{
  const confirmMsg=page==='zones'
    ? t('删除区域「'+entry(project.data,key).name+'」？信道本身不会被删除。','Delete zone "'+entry(project.data,key).name+'"? Channels themselves are not deleted.')
    : t('删除「'+entry(project.data,key).name+'」？已引用的项目需要先解除关联。','Delete "'+entry(project.data,key).name+'"? Unlink referenced items first.');
  if (!finishEditing() || !confirm(confirmMsg)) return;
  try {
    changeItem(key,{deleted:true},true);
    render();
    notice(t('已从本地项目删除，可点击还原。','Removed from local project; click Revert to undo.'));
  } catch(err) {

    $('#error').textContent=err.message;
  }
};
function directoryEditor() {
  const contacts=page==='contacts', zones=page==='zones', supported=directorySupported();
  const c=supported?entry(project.data,key):null;
  $('#editor').classList.remove('profile');
  $('#inputs').replaceChildren();
  $('#error').textContent='';
  $('#undo').disabled=!project.changes.has(key);
  $('#title').textContent=(contacts?t('联系人 ','Contact #'):zones?t('区域 ','Zone #'):t('接收组 ','RX Group #'))+key.slice(1);
  $('#save').hidden=!supported||!!c?.locked;
  if ($('#save').hidden) {
    $('#hint').textContent=supported?t('未知格式，已锁定。','Unknown format; locked.'):
      zones?t('请安装支持区域管理的 Web CPS v3 固件后重新读取电台。','Install Web CPS v3 firmware and re-read the radio to edit zones.'):
      t('请安装支持通讯录的 Web CPS v2+ 固件后重新读取电台。','Install Web CPS v2+ firmware and re-read the radio to edit directory.');
    return;
  }
  $('#deleteEntry').hidden=!c;
  $('#deleteEntry').disabled=false;
  field('name',c?.name||'');
  if (c && !zones) {
    const refs=directoryReferences(project.data,key);
    const caption=document.createElement('small');
    caption.className='wide';
    caption.textContent=refs.length?t('使用中 · '+refs.slice(0,5).join('、')+(refs.length>5?' 等 '+refs.length+' 项':''),'In use · '+refs.slice(0,5).join(', ')+(refs.length>5?' (+'+(refs.length-5)+' more)':'')):t('暂未关联','Not referenced');
    $('#inputs').append(caption);
    $('#deleteEntry').disabled=refs.length>0;
  }
  if (contacts) {
    const kind=field('kind',c?.kind??'1'), number=field('number',c?.number||'');
    let saved=kind.value==='2'?'':number.value;
    kind.onchange=()=>{
      if (kind.value==='2') { saved=number.value; number.value='16777215'; }
      else if (number.readOnly) number.value=saved;
      number.readOnly=kind.value==='2';
    };
    number.readOnly=kind.value==='2';
    $('#hint').textContent=t('通话组请选择组呼并填写 TG 号。单呼填写对方 DMR ID。全呼固定为 16777215。','Choose Group Call for talkgroups (TG), Private Call for DMR IDs, or All Call (fixed 16777215).');
    return;
  }
  const selected=new Set((c?.members||'').split(',').filter(Boolean).map(Number));
  const search=document.createElement('input'), box=document.createElement('div');
  search.className=box.className='wide';
  search.type='search';
  search.placeholder=zones?t('搜索信道编号、名称或频率','Search channel slot, name, or frequency'):t('搜索组呼名称或 TG 号','Search group name or TG');
  search.oninput=e=>{ e.stopPropagation(); for (const row of box.children)
    row.hidden=!row.textContent.toLowerCase().includes(search.value.trim().toLowerCase()); };
  box.id='members';
  $('#inputs').append(search,box);
  if (zones) {
    const available=new Map(), bits=mdcMap(project.data), modes=channelModes(project.data);
    for (let i=1;i<=CAPACITY;i++) {
      const ch=fields(project.data,i,bits,null,modes);
      if (ch) available.set(i,ch);
    }
    const order=[...new Set([...selected,...available.keys()])];
    for (const i of order) {
      const label=document.createElement('label'), cb=document.createElement('input');
      cb.type='checkbox'; cb.value=i; cb.checked=selected.has(i);
      const ch=available.get(i);
      const text=ch?String(i).padStart(4,'0')+' '+(ch.name||t('未命名','Unnamed'))+' · '+(ch.mode==='锁定'?t('锁定','Locked'):ch.mode)+(ch.rx?' '+ch.rx:''):
        String(i).padStart(4,'0')+t(' 空信道，请取消勾选',' Empty channel, please uncheck');
      label.append(cb,text);
      box.append(label);
    }
    function count() {
      const n=box.querySelectorAll('input:checked').length;
      $('#hint').textContent=t('已选 '+n+' / 250 个信道。区域名称最多 16 字节（8 个汉字）。','Selected '+n+' / 250 channels. Zone name max 16 bytes (8 Chinese chars).');
    }
    box.onchange=count;
    count();
    return;
  }
  const available=new Map(directoryList(project.data,'C').filter(c=>c.kind==='1').map(c=>[c.i,c]));
  for (const i of new Set([...selected,...available.keys()])) {
    const label=document.createElement('label'), cb=document.createElement('input');
    cb.type='checkbox'; cb.value=i; cb.checked=selected.has(i);
    label.append(cb,available.has(i)?entryLabel(available.get(i)):'#'+i+t(' 无效成员，请取消勾选',' Invalid member, please uncheck'));
    box.append(label);
  }
  function count() {
    const n=box.querySelectorAll('input:checked').length;
    $('#hint').textContent=t('已选 '+n+' / 32 个组呼。请先在数字联系人中创建组呼。','Selected '+n+' / 32 group calls. Create group-call contacts first.');
  }
  box.onchange=count;
  count();
}
function directoryChoice(k,value) {
  const contact=k==='contact', label=document.createElement('label'), el=document.createElement('select');
  label.className='wide';
  label.textContent=contact?t('发射联系人 / 通话组','TX Contact / Talkgroup'):t('接收组','RX Group');
  el.name=k;
  const items=directoryList(project.data,contact?'C':'G').filter(c=>!c.locked);
  const search=document.createElement('input');
  search.type='search';
  search.placeholder=contact?t('查找联系人、TG 或 ID','Find contact, TG, or ID'):t('查找接收组','Find RX group');
  function fill(current) {
    const query=search.value.trim().toLowerCase();
    el.replaceChildren();
    if (!contact) el.add(new Option(t('关闭','Off'),'0'));
    else if (!current) el.add(new Option(items.length?t('请选择联系人或通话组','Select contact or talkgroup'):t('请先新建数字联系人','Create a contact first'),''));
    for (const c of items) if (String(c.i)===current || entryLabel(c).toLowerCase().includes(query))
      el.add(new Option(entryLabel(c),String(c.i)));
    el.value=current;
    if (el.selectedIndex<0) { el.add(new Option('#'+current+t(' · 未找到，请重新选择',' · Not found, reselect'),current)); el.value=current; }
  }
  fill(value);
  if (items.length>12) {
    search.oninput=e=>{ e.stopPropagation(); fill(el.value); };
    label.append(search);
  }
  label.append(el);
  $('#inputs').append(label);
  if (contact) {
    const add=document.createElement('button');
    add.type='button';
    add.id='newTG';
    add.textContent=t('＋ 新建通话组','＋ New Talkgroup');
    add.onclick=()=>openTalkgroup(c=>{
      items.push(c);
      search.value='';
      fill(String(c.i));
      el.dispatchEvent(new Event('input',{bubbles:true}));
      el.focus();
    });
    $('#inputs').append(add);
  }
}

function editor(draft=null,drafts={}) {
  $('#deleteEntry').hidden=true;
  if (directoryPage()) return directoryEditor();
  const c=fields(project.data,key), isChannel=page==='channels';
  const locked=isChannel?c?.mode==='锁定':!c;
  $('#title').textContent=isChannel?(c?(c.mode==='锁定'?t('锁定','Locked'):c.mode)+t(' · 信道 ',' · Ch '):t('新建信道 ','New Ch '))+String(key).padStart(4,'0'):
    page==='settings'?t('设备设置','Device Settings'):page==='mdc'?'MDC1200':'APRS';
  $('#undo').disabled=!(key==='packet'?profileChanged():project.changes.has(key)) && !pending;
  $('#save').hidden=locked;
  $('#editor').classList.toggle('profile',!isChannel);
  $('#inputs').replaceChildren();
  $('#error').textContent='';
  if (locked) {
    $('#hint').textContent=isChannel?t('此记录使用未支持的格式，仅保留原始数据。','Unsupported record format; raw bytes preserved.'):t('扩展区含未知数据或校验失败，已锁定并保留原始字节。','Extension contains unknown data or bad CRC; locked.');
    return;
  }
  if (isChannel) {
    const data=draft||c||defaults('FM');
    const selector=field('mode',data.mode);
    const native=c && ['AM','SSB'].includes(c.mode);
    if (native) {
      selector.add(new Option(t('保留原厂 ','Keep native ')+c.mode,c.mode));
      selector.value=data.mode;
    }
    if (data.mode==='FM' && !('mdcEnabled' in data) && mdcMap(project.data) && channelModes(project.data))
      Object.assign(data,{mdcEnabled:'0',aprs:'0'});
    selector.onchange=()=>{
      const target=selector.value;
      const old={...data,...Object.fromEntries(new FormData($('form'))),mode:data.mode};
      encodeSignaling(old);
      drafts[data.mode]=old;
      const next=drafts[target]||defaults(target);
      if (!drafts[target] && c && target==='DMR') next.contact='';
      for (const k of ['name','rx','power','txTimeout','skip','joinZone']) if (k in old) next[k]=old[k];
      // A temporary visit to a digital voice editor must not erase the repeater
      // offset or change the TX permission of another mode's draft.
      if (!drafts[target] || (!streamMode(data.mode) && !streamMode(target))) {
        next.tx=old.tx;
        next.listen=old.listen;
      }
      if (streamMode(target) && !drafts[target]) next.listen='1';
      pending=true;
      editor(next,drafts);
      status();
    };
    if (native && data.mode===c.mode || c && data.mode!==c.mode) {
      const note=document.createElement('div');
      note.className='wide signal-info warning';
      note.textContent=dvMode(data.mode)?t('应用后清除原制式参数。','Applying clears the previous mode parameters.'):data.mode==='YSF'?
        t('转为 YSF 后保留收发频率，默认只收。应用后清除原制式参数。','YSF retains both frequencies, defaults to RX only and clears previous mode settings on Apply.'):
        data.mode===c.mode?
        t('机身暂不支持 '+c.mode+' 解调。可保留原调制编辑基本信息，或切换为模拟 FM / 数字 DMR。','Radio firmware does not demodulate '+c.mode+' yet. Keep native modulation or convert to FM / DMR.'):
        t(c.mode+' → '+data.mode+'。保留名称、收发频率、功率和收发权限。应用后原制式专属参数会清除。',c.mode+' → '+data.mode+'. Keeps name, RX/TX frequencies, power, and TX permission; clears mode-specific fields on Apply.');
      $('#inputs').append(note);
    }
    for (const k of Object.keys(data)) {
      if (['contact','group'].includes(k) && hasDirectory(project.data)) directoryChoice(k,data[k]);
      else if (!['mode','aprs','mdcEnabled','joinZone'].includes(k)) field(k,data[k]);
      if (k==='tx' && editableModes.includes(data.mode)) duplexEditor(streamMode(data.mode));
    }
    if (dvMode(data.mode)) {
      const inputs=$('form').elements;
      for (const k of Object.keys(dvDefaults[data.mode])) {
        if (k==='individual') continue;
        const el=inputs[k];
        el.maxLength=({ran:2,can:2,nac:3,radioId:data.mode==='NXDN'?5:8,targetId:5})[k]||
                     (data.mode==='M17'?9:8);
        if (['myCall','urCall','nac'].includes(k)) el.oninput=()=>{el.value=el.value.toUpperCase();};
        else el.inputMode='numeric';
      }
      const note=document.createElement('div');
      note.className='wide signal-info warning';
      note.textContent=({
        NXDN:t('NXDN 4800 · 基带 2.0.1.11。本机和目的 ID 均为 1–65535。组呼填写通话组，个呼填写对方 ID。','NXDN 4800 · HF 2.0.1.11. Both IDs are 1–65535. Use a talkgroup for group calls or the peer ID for private calls.'),
        P25:t('P25 Phase 1 · 基带 2.0.1.11。仅常规明文组呼。本机 ID 1–16777215，通话组 1–65535。机身 NAC 菜单输入十进制，右侧显示十六进制。','P25 Phase 1 · HF 2.0.1.11. Clear conventional groups only. Radio ID 1–16777215, talkgroup 1–65535. The radio accepts decimal NAC and shows hex alongside.'),
        DSTAR:t('D-STAR DV · 基带 2.0.1.12。直通模式，普通呼叫填 CQCQCQ。呼号最多 8 位，支持字母、数字和 /。','D-STAR DV · HF 2.0.1.12. Direct DV, use CQCQCQ for general calls. Up to 8 letters, digits or /.'),
        M17:t('M17 · 基带 2.0.1.13。Codec 2 3200 明文语音，广播填 @ALL。呼号最多 9 位。','M17 · HF 2.0.1.13. Clear Codec 2 3200 voice. Use @ALL for broadcast. Callsigns up to 9 characters.')
      })[data.mode]+t(' 各实验基带需分别安装，转换信道默认只收。',' Install the matching experimental baseband. Converted channels default to RX only.');
      $('#inputs').append(note);
    }
    if (data.mode==='YSF') {
      const {ysfCall,rxDgid,txDgid}=$('form').elements;
      ysfCall.maxLength=10;
      ysfCall.oninput=()=>{ysfCall.value=ysfCall.value.toUpperCase();};
      for (const dg of [rxDgid,txDgid]) {
        dg.inputMode='numeric';
        dg.maxLength=2;
        dg.value=dg.value.padStart(2,'0');
      }
      const note=document.createElement('div');
      note.className='wide signal-info warning';
      note.textContent=t('DN 直通选同频。接入中继时，接收填下行，发射填上行，按中继要求设置收发 DG-ID。发射需填写呼号并允许收发。请配套升级主控和基带。','Choose simplex or set repeater output as RX and input as TX. Match the repeater DG-IDs. TX requires a callsign and TX permission. Update both controller and baseband.');
      $('#inputs').append(note);
    }
    if (data.mode==='APRS'||'mdcEnabled' in data) signalEditor(data);
    if (!c && hasZones(project.data)) {
      const label=document.createElement('label'), zone=document.createElement('select');
      label.className='wide';
      zone.name='joinZone';
      zone.add(new Option(t('不加入区域','None'),''));
      for (const z of directoryList(project.data,'Z')) if (!z.locked)
        zone.add(new Option('Z'+z.i+' · '+z.name,'Z'+z.i));
      zone.value=draft?.joinZone??activeZone;
      label.append(t('加入区域','Add to zone'),zone);
      $('#inputs').append(label);
    }
    const powers=powerMap(project.data);
    $('#hint').textContent=(powers?t('全局功率为「'+options.userPower[powers.user]+'」，可在设备设置修改。超低档输出待实测。','Global power is "'+options.userPower[powers.user]+'" (editable in Settings). Ultra-low output is experimental. '):t('功率扩展区受保护，仅能设置原厂高低档。','Power extension protected; stock Low/High only. '))+
      (data.mode==='APRS'?t('使用支持 APRS 收发的基带。按住 PTT 发一包，发完自动接收。','Requires an APRS TX/RX baseband. Hold PTT for one packet, then RX resumes automatically. '):data.mode==='FM'?t('亚音可留空，或填写 88.5、D023N、D023I。','Tones: blank, 88.5, D023N, or D023I. ')+
      ('mdcEnabled' in data?'':t('信道数据扩展区未知或校验失败，已锁定。','Channel data extension locked. ')):data.mode==='DMR'?t('发射目标在数字联系人中管理。接收组只包含组呼。','Manage TX targets in Contacts. RX groups accept group calls only. '):'')+
      t('名称最多 16 个英文字符或 8 个汉字。','Name max 16 ASCII bytes (8 Chinese chars). ')+(!c?t('新信道默认只收。','New channels default to RX only.'):'');
  } else {
    if (page==='settings' && project.edits.get('settings')?.compactPower==='1') c.compactPower='1';
    if (key==='packet') {
      if (page==='mdc') mdcEditor(c); else profileEditor(c);
      relatedChannels();
    }
    else deviceEditor(c);
    $('#hint').textContent=page==='settings'?t('本机 DMR ID 范围 1–16776415。写入后重启电台生效。标注「保留原值」的项目在未修改时按原样写回。','Device DMR ID range 1–16776415. Reboot radio after writing. "Keep original" fields remain untouched unless modified.'):
      page==='mdc'?t('本机 ID 使用四位十六进制。请在 FM 信道选择 MDC1200，按 PTT 时发送 ID。','4-digit hex ID. Select MDC1200 on an FM channel to transmit ID on PTT.'):
      t('呼号可加 -1 至 -15。短信最多 67 个可打印 ASCII 字符。位置由用户填写，不会自动定位或定时发射。','Callsign supports SSID -1 to -15. Messages up to 67 printable ASCII chars. Position is manual (no GPS or auto-beacon).');
  }
}
function render() {
  pending=false;
  for (const b of tabs) b.classList.toggle('active',b.dataset.page===page && !activeZone);
  zoneNavigation();
  const isMaint=page==='maintenance';
  $('#list').hidden=page!=='channels';
  $('#directory').hidden=!directoryPage();
  $('#editor').hidden=isMaint;
  if ($('#maintenance')) $('#maintenance').hidden=!isMaint;
  if (isMaint) {
    renderMaintenance();
    status();
    return;
  }
  $('#editor').scrollTop=0;
  if (directoryPage()) directoryTable();
  if (page==='channels') table();
  editor();
  restoreDraft();
  status();
}
function show(next) {
  project=next;
  activeZone='';
  resetEditing();
  page='channels';
  key=selected=firstSlot(false)||1;
  $('#search').value=$('#filter').value='';
  render();
}
let selected=1;
for (const b of tabs) b.onclick=()=>{
  if (!canLeave()) return;
  if (page==='channels') selected=key;
  if (activeZone) $('#search').value=$('#filter').value='';
  activeZone='';
  page=b.dataset.page;
  if (directoryPage()) {
    $('#find').value=$('#kindFilter').value='';
    key=directoryType()+(entries()[0]?.i||1);
  } else key=page==='channels'?selected:page==='mdc'?'packet':page;
  render();
};
initEditing();
initChannelWorkspace();
initBulk();
$('form').oninput=()=>{ pending=true; $('#undo').disabled=false; status(); };
function applyForm() {
  try {
    const p={...(key==='packet'?fields(project.data,key):{}),...Object.fromEntries(new FormData($('#edit')))};
    if (page==='groups' || page==='zones') p.members=[...$('#members').querySelectorAll('input:checked')].map(el=>el.value).join(',');
    const coords=$('.coords');
    if (coords && (coords.children[0].value || coords.children[1].value))
      p.position=convertedPosition(coords,p.position);
    if (page==='channels') {
      encodeSignaling(p);
    }
    for (const k of ['mdc','call','target','rt','tt','via1','via2']) if (k in p) p[k]=p[k].trim().toUpperCase();
    const zone=p.joinZone;
    delete p.joinZone;
    if (zone) {
      const next=project.fork();
      next.save(key,p);
      addMembers(next,zone,[key]);
      commit(next);
    } else changeItem(key,p);
    draftsByItem.delete(draftId());
    pending=false;
    return true;
  } catch (err) { $('#error').textContent=err.message; return false; }
}
$('#edit').onsubmit=e=>{
  e.preventDefault();
  if (applyForm()) {
    render();
    notice(t('已应用到'+(project.demo?'示例':'本地')+'项目，尚未写入电台。','Applied to '+(project.demo?'sample':'local')+' project (not yet written to radio).'));
  }
};
function profileChanged() {
  const base=fields(project.base,'packet'), current=fields(project.data,'packet');
  return base && Object.keys(base).some(k=>(k==='mdc')===(page==='mdc') && base[k]!==current[k]);
}
$('#undo').onclick=()=>{
  if (!pending) {
    if (key==='packet') {
      const current=fields(project.data,key);
      for (const [k,v] of Object.entries(fields(project.base,key)))
        if ((k==='mdc')===(page==='mdc')) current[k]=v;
      changeItem(key,current);
    } else changeItem(key,null);
  }
  draftsByItem.delete(draftId());
  render();
  notice(t('已还原当前项。','Reverted current item.'));
};
$('#download').onclick=()=>{
  if (!finishEditing()) return;
  const a=document.createElement('a');
  a.href=URL.createObjectURL(new Blob([project.export()],{type:'application/json'}));
  a.download='DM-UV4R-'+(project.demo?'demo-':'')+Date.now()+'.json';
  a.click();
  setTimeout(()=>URL.revokeObjectURL(a.href),1000);
};
function replaceOK() {
  return finishEditing() && (!project.edits.size || confirm(t('替换当前项目？未导出的修改将丢失。','Replace current project? Unexported changes will be lost.')));
}
$('#load').onclick=()=>{ if (replaceOK()) $('#file').click(); };
$('#file').onchange=async e=>{
  const file=e.target.files[0];
  e.target.value='';
  if (!file) return;
  try {
    check(file.size<=4000000,t('文件过大','File is too large'));
    const next=Project.open(await file.text()).withDirectory(radio?.snapshot);
    check(!radio?.ready || same(next.base,radio.snapshot),t('项目与电台原始数据不符，已拒绝加载','Project baseline does not match connected radio'));
    show(next);
    notice(project.demo?introText():t('已打开项目。写入前须连接并读取原电台，比对项目基准。','Project loaded. Connect & read the matching radio before writing.'));
  } catch (err) { notice(err.message,true); }
};
async function disconnect() {
  const r=radio;
  radio=null;
  if (r) await r.close();
}
async function run(action) {
  if (busy) return;
  busy=true;
  $('main').inert=$('header').inert=true;
  try { await action(); }
  catch (err) {
    const started=radio?.started;
    const adapter=radio?.adapter;
    const reconnect=adapter==='PL2303' && !radio.ready && /Mac/.test(navigator.platform);
    await disconnect().catch(()=>{});
    const prefix=adapter?adapter+' · ':'';
    const message=err.name==='NotFoundError'?t('未选择串口。','No serial port selected.'):err.message;
    const hint=reconnect?t(' 若电台已在等待连接，请先保留本地修改，再双击 web-cps/reconnect.command 重连编程线。',' If the radio is waiting, keep local edits and run web-cps/reconnect.command to reset the PL2303 cable.'):'';
    notice(prefix+(started?t('部分数据可能已写入，请重启后重新读取核对。','Some sectors may have been written; reboot and re-read to verify. '):'')+message+hint,true);
  } finally {
    busy=false;
    $('main').inert=$('header').inert=false;
    status();
  }
}
$('#close').onclick=()=>run(async()=>{ await disconnect(); if (page==='maintenance') renderMaintenance(); notice(t('连接已断开，本地项目已保留。','Disconnected. Local project preserved.')); });
async function connectRadio() {
  check(localPort || navigator.serial,t('此环境无法使用 Web Serial，请用桌面 Chrome 或 Edge 在 localhost 打开。','Web Serial is unavailable here. Use desktop Chrome/Edge or run python3 web-cps/local.py.'));
  if (!radio) {
    if (localPort) {
      const path=$('#adapter').value;
      check(path,t('请先选择串口','Please select a serial port first'));
      radio=new LocalRadio(path);
    } else {
      const port=await navigator.serial.requestPort({});
      const adapter=adapterName(port.getInfo());
      radio=new Radio(port);
      radio.adapter=adapter;
    }
    notice(radio.adapter+t(' · 正在确认电台型号和写入权限…',' · Checking radio model and write permission…'));
    await radio.open();
  }
}
$('#read').onclick=()=>run(async()=>{
  if (!finishEditing()) return;
  await connectRadio();
  const snapshot=await radio.readSnapshot(report);
  if (!validSettings(snapshot)) {
    notice(t('主设置区标记无效，当前项目未变。可打开「默认写频配置」备份原始数据并恢复。','Invalid settings marker. Project unchanged. Open Default Codeplug to save the raw data and recover.'),true);
    return;
  }
  const result=new Project(snapshot.slice());
  if (project.edits.size && !project.demo) {
    const upgraded=project.withDirectory(result.base);
    if (upgraded!==project) show(upgraded);
  }
  if (project.edits.size && !project.demo && same(project.base,result.base)) {
    notice(t('电台数据与项目基准一致，已保留本地修改。','Radio matches project baseline; local edits preserved.'));
    return;
  }
  if (project.edits.size && !confirm(t('电台数据与当前项目不同。放弃本地修改，打开读取结果？','Radio data differs from current project. Discard local edits and load radio data?'))) {
    notice(t('已保留本地项目，请导出后再重新读取。','Kept local project. Export before re-reading.'));
    return;
  }
  show(result);
  notice(radio.writable?t('已读取电台。修改保留在本地，写入前可核对差异。','Radio read complete. Review local edits before writing.'):t('已读取电台。当前连接为只读，可导出和离线编辑。','Radio read complete. This connection is read-only. Export or edit offline.'));
});
function defaultStatus(snapshot,count,needsPort) {
  if (needsPort) return t('请先在右上角选择串口。','Select a serial port at the top first.');
  if (!snapshot) return t('电台进入「设置 → 电脑写频」后连接。检查时只读取数据，即使原配置损坏也可继续。',
    'Open Settings → PC programming on the radio. The check only reads data and accepts damaged settings.');
  const prefix=radio.adapter+' · Web CPS v'+radio.version+' · '+(validSettings(snapshot)?'':t('主设置标记无效 · ','Invalid settings marker · '));
  if (!radio.writable) return prefix+t('只读连接，无法写入。','Read-only connection.');
  if (!count) return prefix+t('已经是默认配置，无需写入。','Defaults already installed. No write needed.');
  return prefix+t('将改写 '+count+' 个扇区。建议先备份，写入期间请保持供电和连接。',
    count+' sector(s) will change. Back up first and keep power and cable connected.');
}
function reviewDefaults() {
  const dialog=$('#defaultDialog'), proceed=$('#defaultProceed'), ack=$('#defaultAck');
  const snapshot=radio?.snapshot, target=defaultCodeplug(snapshot);
  const count=snapshot?changedSectors(snapshot,target).length:0;
  const scope=[t('设置和信道','settings and channels')];
  if (hasDirectory(target)) scope.push(t('联系人和接收组','contacts and RX groups'));
  if (hasZones(target)) scope.push(t('区域','zones'));
  $('#defaultScope').textContent=t('恢复'+scope.join('、')+'。全部信道只收，DMR ID 为占位值 1。保留禁发频段、校准和字库。',
    'Reset '+scope.join(', ')+'. All channels are RX only. DMR ID 1 is a placeholder. TX exclusions, calibration and fonts are preserved.');
  const rows=[];
  for (let i=1;i<=CAPACITY && !blank(record(target,i));i++) {
    const c=fields(target,i);
    rows.push(i+'  '+c.name.padEnd(12)+c.rx+' MHz');
  }
  $('#defaultChannels').textContent=rows.join('\n');
  const backup=$('#defaultBackup');
  backup.hidden=!snapshot;
  const valid=snapshot && validSettings(snapshot);
  backup.textContent=valid?t('导出原项目','Export original project'):t('保存原始写频数据 (.bin)','Save raw codeplug (.bin)');
  backup.onclick=()=>valid?downloadBlob(new Project(snapshot).export(),'DM-UV4R-before-reset-'+Date.now()+'.json','application/json'):
    downloadBlob(snapshot,'DM-UV4R-raw-v'+radio.version+'-'+Date.now()+'.bin');
  $('#defaultDownload').textContent=t('下载默认项目','Download defaults');
  $('#defaultDownload').onclick=()=>downloadBlob(new Project(defaultCodeplug(new Uint8Array(target.length).fill(255))).export(),
    'DM-UV4R-default.json','application/json');
  const needsPort=localPort && !snapshot && !$('#adapter').value;
  $('#defaultStatus').textContent=defaultStatus(snapshot,count,needsPort);
  $('#defaultWarning').hidden=!count || !radio.writable;
  $('#defaultWarning span').textContent=t('我确认覆盖上述写频数据，包括锁定记录、个人 ID、APRS / MDC 参数和功率记录。此操作无法撤销。',
    'Overwrite these data, including locked records, personal IDs, APRS / MDC settings and power history. This cannot be undone.');
  ack.checked=false;
  proceed.textContent=snapshot?t('写入默认配置','Write defaults'):t('连接并检查','Connect & check');
  proceed.disabled=!!snapshot || needsPort;
  ack.onchange=()=>{ proceed.disabled=!ack.checked || !count || !radio.writable; };
  $('#defaultCancel').onclick=()=>dialog.close();
  proceed.onclick=()=>{
    if (!dialog.open || proceed.disabled || busy) return;
    if (snapshot) {
      if (!ack.checked || !count || !radio?.writable || radio.snapshot!==snapshot) return;
      if ((pending || draftsByItem.size || project.edits.size) &&
          !confirm(t('写入成功后将替换当前项目，未导出的编辑和草稿会丢失。仍要写入吗？',
            'Writing defaults will replace this project and discard unsaved edits and drafts. Continue?'))) return;
    }
    dialog.close();
    return run(async()=>{
      if (!snapshot) {
        await connectRadio();
        await radio.readSnapshot(report);
        if (page==='maintenance') renderMaintenance();
        notice(t('已读取写频区，尚未写入。','Codeplug read. Nothing written.'));
        reviewDefaults();
        return;
      }
      const restored=await radio.programDefaults(report);
      await disconnect();
      show(restored);
      notice(t('默认配置已写入并回读验证。请重启电台，发射前设置个人 ID 和收发权限。','Defaults written and verified. Restart the radio. Set your IDs and TX permissions before transmitting.'));
    });
  };
  dialog.showModal();
}
$('#defaults').onclick=()=>{ if (!busy) reviewDefaults(); };
$('#write').onclick=()=>{
  if (!finishEditing() || $('#write').disabled) return;
  try { checkPackets(project); validateDirectory(project); reviewChanges(); }
  catch (err) { notice(err.message,true); }
};
$('#cancel').onclick=()=>$('dialog').close();
$('#confirm').onclick=()=>{
  if (!$('#review').open || $('#write').disabled) return;
  $('dialog').close();
  run(async()=>{
    await radio.program(project,report);
    await disconnect();
    show(new Project(project.data));
    notice(t('写入完成，所有修改扇区回读一致。请重启电台。','Write complete and verified. Please reboot the radio.'));
  });
};
window.onbeforeunload=e=>{
  if (busy || pending || draftsByItem.size || project.edits.size) { e.preventDefault(); e.returnValue=true; }
};
window.addEventListener('pagehide',()=>{
  if (localPort && radio && !busy) disconnect().catch(()=>{});
});
if (typeof initMaintenanceInputs==='function') initMaintenanceInputs();
$('#langToggle').onclick=()=>setLang(LANG==='en'?'zh':'en');
applyStaticI18n();
show(project);
notice(introText());
async function refreshPorts(auto=false) {
  const select=$('#adapter'), previous=select.value;
  select.replaceChildren(new Option(t('正在查找串口…','Scanning serial ports…'),''));
  $('#refreshPorts').disabled=true;
  status();
  try {
    const response=await fetch('ports');
    check(response.ok,t('请重启本机 CPS 服务以加载串口选择功能。','Restart local CPS server to enable serial port selection.'));
    const {ports,fixed,readonly}=await response.json();
    select.dataset.readonly=String(!!readonly);
    select.replaceChildren(new Option(ports.length?t('请选择串口','Select serial port'):t('未找到串口','No serial ports found'),''));
    for (const path of ports) select.add(new Option(path,path));
    select.value=fixed || (ports.includes(previous)?previous:'');
    status();
    if (page==='maintenance') renderMaintenance();
    if (auto && fixed) $('#read').click();
  } catch (err) {
    select.replaceChildren(new Option(t('串口列表不可用','Port list unavailable'),''));
    notice(err.message,true);
  } finally {
    $('#refreshPorts').disabled=false;
    status();
    if (page==='maintenance') renderMaintenance();
  }
}
if (localPort) {
  const auto=location.hash==='#connect';
  if (auto) history.replaceState(null,'',location.pathname);
  $('#adapter').onchange=()=>{ status(); if (page==='maintenance') renderMaintenance(); };
  $('#refreshPorts').onclick=()=>refreshPorts();
  refreshPorts(auto);
}

'use strict';
const $ = s => document.querySelector(s);
const localPort=typeof LocalRadio!=='undefined';
const tabs = document.querySelectorAll('nav>button');
const pl2303={usbVendorId:0x067b,usbProductId:0x2303};
function adapterName(info) {
  const {usbVendorId:vid,usbProductId:pid}=info;
  if (vid===pl2303.usbVendorId && pid===pl2303.usbProductId) return 'PL2303';
  if (vid===0x1a86 && pid===0x7523) return 'WCH CH340';
  if (vid===undefined || pid===undefined) return '串口';
  return [vid,pid].map(x=>x.toString(16).padStart(4,'0')).join(':');
}
const defaults = mode => ({
  name:'',mode,rx:'438.50000',tx:'438.50000',power:'0',listen:'1',skip:'0',
  ...(mode==='FM'?{rt:'',tt:'',narrow:'1'}:{color:'1',slot:'1',contact:'1',group:'0',id:''})
});
function example() {
  const data=new Uint8Array(FULL_SIZE).fill(255);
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
    ['V 段直频','FM','145.50000'],['APRS 监听','FM','144.64000',undefined,{listen:'1',aprs:'4'}],
    ['数字直频','DMR','438.25000'],['备用信道','FM','433.50000']
  ];
  rows.forEach(([name,mode,rx,tx=rx,opts],i)=>update(data,i+1,{...defaults(mode),name,rx,tx,listen:'0',...opts}));
  return new Project(data,true);
}
let project=example(), page='channels', key=1, radio=null, pending=false, busy=false;
const intro='示例项目仅供预览。请在电台「工具」中选择「电脑写频」或「电脑备份」，再连接并读取。';
function notice(text,bad=false) {
  $('#notice').textContent=text;
  $('#notice').classList.toggle('bad',bad);
}
function report(label,n,total) { notice(label+'  ·  '+n+' / '+total+'　请保持连接'); }
function status() {
  const online=radio?.ready;
  $('#state').textContent=online?radio.adapter+(radio.writable?' · 可写':' · 只读'):'未连接';
  $('#state').classList.toggle('online',!!online);
  $('#close').hidden=!online;
  $('#adapter').hidden=$('#refreshPorts').hidden=!!online || !localPort;
  $('#read').disabled=localPort && !online && !$('#adapter').value;
  $('#read').textContent=online?'重新读取':localPort?'读取本机串口':'连接并读取';
  $('#write').disabled=busy || pending || !online || !radio.writable || project.demo ||
    !project.edits.size || !radio.snapshot || !same(radio.snapshot,project.base);
  $('#download').disabled=pending;
  $('#source').textContent=(project.demo?'示例项目 · 禁止写入':'DM-UV4R · 本地项目')+'　/　Web CPS v'+(project.data.length===FULL_SIZE?'2':'1 · 通讯录不可用');
  $('#changes').textContent=(pending?'表单尚未应用　·　':'')+project.edits.size+' 项修改　/　'+project.sectors().length+' 个扇区';
}
function canLeave() { return !pending || confirm('放弃表单内尚未应用的修改？'); }
function firstSlot(empty) {
  for (let i=1;i<=CAPACITY;i++) if (blank(record(project.data,i))===empty) return i;
}
function table() {
  const q=$('#search').value.toLowerCase().trim(), type=$('#filter').value;
  const body=$('tbody');
  body.replaceChildren();
  const map=mdcMap(project.data), powers=powerMap(project.data), modes=channelModes(project.data);
  let count=0;
  for (let i=1;i<=CAPACITY;i++) {
    const c=fields(project.data,i,map,powers,modes);
    if (!c) continue;
    count++;
    const number=String(i).padStart(4,'0');
    const signal=c.mdcEnabled==='1'?'MDC':options.aprs[c.aprs]||'';
    if (type && type!==c.mode && !signal.startsWith(type)) continue;
    const target=c.mode==='DMR' && project.data.length===FULL_SIZE && +c.contact<=limits.C ?
      entry(project.data,'C'+c.contact):null;
    const destination=target && !target.locked ? ['ID ','TG ','全呼 '][target.kind]+target.number:'';
    if (![number,c.name,c.rx,c.tx,signal,target?.name,destination].join(' ').toLowerCase().includes(q)) continue;
    const row=body.insertRow();
    row.dataset.slot=i;
    row.tabIndex=0;
    row.classList.toggle('selected',key===i);
    row.classList.toggle('modified',project.edits.has(i));
    row.onclick=()=>{ if (canLeave()) { key=i; render(); } };
    row.onkeydown=e=>{ if (e.key==='Enter') row.click(); };
    const tag=document.createElement('span');
    tag.textContent=tag.className=c.mode;
    row.insertCell().textContent=number;
    const name=row.insertCell();
    name.textContent=c.name||'—';
    if (c.mode==='DMR') {
      const info=document.createElement('small');
      info.className='dmr-info';
      info.textContent=(destination||'联系人 #'+c.contact)+' · CC'+c.color+' · TS'+c.slot;
      name.append(info);
    }
    const cell=row.insertCell();
    cell.append(tag);
    if (signal && signal!=='关闭') {
      const badge=document.createElement('small');
      badge.className='signal';
      badge.textContent=signal;
      cell.append(badge);
    }
    row.insertCell().textContent=c.rx||'—';
    row.insertCell().textContent=c.tx||'—';
    row.insertCell().textContent=!c.tx?'—':c.listen==='1'?'只收':c.power==='3'?'全局·'+options.userPower[powers.user]:options.power[c.power];
  }
  $('#count').textContent=count+' / 1024';
  $('#empty').hidden=!!body.rows.length;
  $('#add').disabled=count===1024;
  organize();
}
const labels={kind:'呼叫类型',number:'DMR ID / TG',members:'组呼成员编号',signal:'信道数据模式',aprs:'APRS',via1:'第一跳 · 可留空直发',via2:'第二跳 · 可选',compactPower:'机身功率记录',userPower:'全局用户功率',mdcEnabled:'MDC1200',name:'信道名',rx:'接收频率 · MHz',tx:'发射频率 · MHz',power:'功率',listen:'收发方式',
  skip:'扫描',narrow:'带宽',rt:'接收亚音',tt:'发射亚音',color:'色码 · 0–15',slot:'时隙',contact:'联系人序号 · 从 1 起',
  group:'接收组 · 0 关闭',id:'信道 ID · 留空沿用设备 ID',dmr:'本机 DMR ID',sql:'模拟静噪等级',
  backlight:'背光开关',light:'背光亮度',autoLock:'自动锁键',lightTime:'背光时长',contrast:'屏幕对比度',
  fmMic:'麦克风增益',fmSpeaker:'扬声器增益',glitch:'邻道抑制门限',dmrSql:'数字静噪等级',
  mdc:'MDC1200 ID · 十六进制',call:'APRS 本机呼号',target:'目标呼号',
  position:'位置与符号',text:'短消息 · 最多 67 字符',mode:'信道制式'};
const options={kind:kinds,signal:['普通语音','MDC1200 · PTT ID','APRS · 按 PTT 发位置','APRS · 按 PTT 发短信','APRS · 仅接收'],
  aprs:{0:'关闭',2:'APRS 位置',3:'APRS 短信',4:'APRS 监听'},compactPower:['保留记录','整理并保留当前功率'],mdcEnabled:['关闭','开启'],power:['低','高','超低','跟随全局'],userPower:['低','高','超低'],listen:['收发','只收'],skip:['参与','跳过'],narrow:['宽带','窄带'],slot:{1:'TS 1',2:'TS 2'},mode:{FM:'模拟 FM',DMR:'数字 DMR'}};
// Match stock_timeout_ms() on the radio. The stored byte is an index.
function timeoutChoices(off) {
  return Array.from({length:64},(_,i)=>{
    if (!i) return off;
    const seconds=i<=3?5*i:15*(i-2);
    return [seconds>=60?Math.floor(seconds/60)+' 分':'',seconds%60?seconds%60+' 秒':''].filter(Boolean).join(' ');
  });
}
for (const [name,[,max]] of Object.entries(deviceBytes))
  options[name]=Array.from({length:max+1},(_,i)=>String(i));
Object.assign(options,{
  backlight:['关闭','开启'],light:['0 · 熄灭','1 · 最暗','2','3','4 · 最亮'],
  lightTime:timeoutChoices('常亮'),autoLock:timeoutChoices('关闭')
});
options.sql[0]='0 · 静噪常开';
function field(k,value,parent=$('#inputs')) {
  const label=document.createElement('label'), choices=options[k];
  label.textContent=k==='name' && directoryPage()?(page==='contacts'?'联系人名称':'接收组名称'):labels[k];
  label.classList.toggle('wide',['name','position','text','mdc','dmr','id','signal'].includes(k));
  const el=document.createElement(choices?'select':'input');
  if (choices) for (const [v,title] of Object.entries(choices)) el.add(new Option(title,v));
  if (k==='power' && !powerMap(project.data)) el.options.length=2;
  if (Object.hasOwn(deviceBytes,k) && !Object.hasOwn(choices,value))
    el.add(new Option('保留原值 · '+value,value));
  el.name=k;
  el.value=value;
  el.placeholder=({via1:'直发留空',via2:'可选',position:'3112.00N/12130.00E-',rt:'无',tt:'无',call:'CALL-7'})[k]||'';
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
function signalEditor(data) {
  const mode=field('signal',data.mdcEnabled==='1'?'1':data.aprs);
  const box=document.createElement('div'), summary=document.createElement('div'), link=document.createElement('button');
  box.className='wide signal-info';
  link.type='button';
  link.textContent='应用信道并设置通信参数 →';
  link.onclick=()=>{
    $('form').requestSubmit();
    if (!$('#error').textContent) $(mode.value==='1'?'[data-page=mdc]':'[data-page=packet]').click();
  };
  box.append(summary,link);
  $('#inputs').append(box);
  function describeSignal() {
    const p=fields(project.data,'packet');
    const issue=packetIssue({aprs:mode.value,listen:$('form').elements.listen.value},p);
    box.hidden=mode.value==='0';
    box.classList.toggle('warning',!!issue);
    summary.textContent=issue || ({
      1:p?.mdc && p.mdc!=='0000'?'本机 ID '+p.mdc+' · 发话前发送 ID':'未设 ID，仅接收 MDC',
      2:(p?.call||'')+' · '+(p?.position||'')+' · 按住 PTT 发送一次',
      3:(p?.call||'')+' → '+(p?.target||'')+' · '+(p?.text||''),
      4:'接收位置和短信，PTT 禁发。绿色功能键查看最近接收。'
    })[mode.value] || '';
  }
  mode.onchange=$('form').elements.listen.onchange=describeSignal;
  describeSignal();
}

function coordinate(value,lat) {
  const number=Number(value);
  check(/^[+-]?(?:\d+(?:\.\d*)?|\.\d+)$/.test(value.trim()) && Number.isFinite(number) && Math.abs(number)<=(lat?90:180),'请检查纬度和经度范围');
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
  card('本机与功率',['dmr','userPower','compactPower'],
    'userPower' in c?'信道独立 ID 优先。全局功率仅影响跟随信道，机身还可保存 '+powerMap(project.data).remaining+' 次功率设置。':'功率扩展区未知或校验失败，已锁定。');
  const display=card('屏幕与按键',['backlight','light','lightTime','contrast','autoLock'],'');
  const refresh=()=>{
    const get=name=>display.querySelector('[name='+name+']');
    const off=get('backlight').value==='0'||get('light').value==='0';
    display.querySelector('p').textContent=(off?'当前背光不亮，开启背光并选择非零亮度才能点亮。':'')+
      (get('autoLock').value==='0'?'长按 * 键可手动锁键和解锁。':'自动锁键后，长按 * 键解锁。');
  };
  display.onchange=refresh;
  refresh();
  card('FM 模拟',['sql','glitch','fmMic','fmSpeaker'],
    '静噪等级越高，弱信号越难打开静噪。增益为机内档位，建议小幅调整。');
  card('DMR 数字',['dmrSql'],'数字静噪独立于模拟静噪。色码、时隙和呼叫目标在信道管理中设置。');
}
function profileEditor(c) {
  const identity=section('APRS  ·  本机与转发路径');
  field('call',c.call,identity);
  if ('via1' in c) {
    field('via1',c.via1,identity);
    field('via2',c.via2,identity);
  } else group('路径区受保护，APRS 发射不可用',identity);
  const location=section('位置包  ·  使用十进制度或直接填写报文');
  const position=field('position',c.position,location);
  const box=document.createElement('div');
  box.className='wide coords';
  box.innerHTML='<input aria-label="纬度" placeholder="纬度，南为负"><input aria-label="经度" placeholder="经度，西为负"><button type="button">转换坐标</button>';
  position.parentNode.before(box);
  position.oninput=()=>{ box.children[0].value=box.children[1].value=''; };
  box.lastChild.onclick=()=>{
    try {
      position.value=convertedPosition(box,position.value);
      position.dispatchEvent(new Event('input',{bubbles:true}));
      $('#error').textContent='';
    } catch (err) { $('#error').textContent=err.message; }
  };
  const message=section('短信  ·  按 PTT 发送给指定呼号');
  field('target',c.target,message);
  field('text',c.text,message);
}
function mdcEditor(c) {
  const mdc=section('MDC1200  ·  0000 仅接收');
  field('mdc',c.mdc,mdc);
}
function relatedChannels() {
  group('关联的 FM 信道  ·  点击返回信道');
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
        if (!confirm('应用当前通信参数到项目并返回信道？')) return;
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
  if (!links.childElementCount) links.textContent='还没有关联信道。到信道管理选择 FM 信道，设置「信道数据模式」。';
  $('#inputs').append(links);
}
let historyStack=[];
function organize() {
  const row=$('tr.selected');
  const slot=r=>Number(r?.dataset.slot);
  const movable=i=>i && channel(record(project.data,i))?.mode!=='锁定';
  const ok=row && movable(key);
  $('#up').disabled=!ok || !movable(slot(row?.previousElementSibling));
  $('#down').disabled=!ok || !movable(slot(row?.nextElementSibling));
  $('#remove').disabled=!ok;
  $('#revert').disabled=!historyStack.length;
}
function rearrange(step) {
  if (pending) return notice('请先应用或还原当前表单。',true);
  const row=$('tr.selected');
  const to=step?Number((step<0?row.previousElementSibling:row.nextElementSibling).dataset.slot):0;
  if (!to && !confirm('删除信道 '+key+'「'+channel(record(project.data,key)).name+'」？此编号将留空，分区仍引用原编号。')) return;
  try {
    const next=project.rearrange(key,to);
    historyStack.push({project,key});
    if (historyStack.length>30) historyStack.shift();
    project=next;
    key=to||Number((row.nextElementSibling||row.previousElementSibling)?.dataset.slot)||firstSlot(false)||1;
    render();
    $('tr.selected')?.scrollIntoView({block:'nearest'});
    notice((to?'已交换信道编号。':'已清空该信道。')+'分区和开机记忆仍按原编号引用。尚未写入电台。');
  } catch(err) { notice(err.message,true); }
}
$('#up').onclick=()=>rearrange(-1);
$('#down').onclick=()=>rearrange(1);
$('#remove').onclick=()=>rearrange(0);
$('#revert').onclick=()=>{
  if (!canLeave() || !historyStack.length) return;
  ({project,key}=historyStack.pop());
  render();
  $('tr.selected')?.scrollIntoView({block:'nearest'});
  notice('已撤销上一次信道操作。');
};

const directoryPage=()=>page==='contacts'||page==='groups';
const directoryType=()=>page==='contacts'?'C':'G';
const entries=()=>project.data.length===FULL_SIZE?directoryList(project.data,directoryType()):[];
function directoryTable() {
  const all=entries(), contacts=page==='contacts', filter=$('#kindFilter'), root=$('#entries');
  const query=$('#find').value.trim().toLowerCase();
  filter.hidden=!contacts;
  $('#directoryTitle').textContent=(contacts?'数字联系人':'接收组')+' · '+all.length;
  $('#createEntry').disabled=project.data.length!==FULL_SIZE || all.length>=limits[directoryType()];
  root.replaceChildren();
  const table=document.createElement('table');
  const body=document.createElement('tbody');
  for (const c of all) {
    if ((filter.value && filter.value!==c.kind) || !entryLabel(c).toLowerCase().includes(query)) continue;
    const k=directoryType()+c.i, row=body.insertRow();
    row.classList.toggle('selected',key===k);
    row.classList.toggle('modified',project.edits.has(k));
    row.insertCell().textContent='#'+c.i;
    row.insertCell().textContent=c.name||'未命名';
    row.insertCell().textContent=c.locked?'锁定':contacts?kinds[c.kind]:'组呼成员';
    row.insertCell().textContent=c.locked?'—':contacts?c.number:c.members.split(',').filter(Boolean).length+' / 32';
    row.tabIndex=0;
    row.onclick=()=>{ if (canLeave()) { key=k; render(); } };
    row.onkeydown=e=>{ if (e.key==='Enter') row.click(); };
  }
  table.append(body);
  if (body.rows.length) root.append(table);
  else root.textContent=all.length?'没有匹配的条目':'暂无数据';
}
$('#find').oninput=$('#kindFilter').onchange=directoryTable;
$('#createEntry').onclick=()=>{
  if (!canLeave()) return;
  const used=new Set(entries().map(c=>c.i));
  let i=1;
  while (used.has(i)) i++;
  key=directoryType()+i;
  $('#find').value=$('#kindFilter').value='';
  render();
  $('form').elements.name.focus();
};
$('#deleteEntry').onclick=()=>{
  if (!canLeave() || !confirm('删除「'+entry(project.data,key).name+'」？已引用的项目需要先解除关联。')) return;
  const old=project.changes.get(key);
  try {
    project.save(key,{deleted:true});
    validateDirectory(project);
    historyStack=[];
    render();
    notice('已从本地项目删除，可点击还原。');
  } catch(err) {
    project.save(key,old||null);
    $('#error').textContent=err.message;
  }
};
function directoryEditor() {
  const contacts=page==='contacts', supported=project.data.length===FULL_SIZE;
  const c=supported?entry(project.data,key):null;
  $('#editor').classList.remove('profile');
  $('#inputs').replaceChildren();
  $('#error').textContent='';
  $('#undo').disabled=!project.changes.has(key);
  $('#title').textContent=(contacts?'联系人 ':'接收组 ')+key.slice(1);
  $('#save').hidden=!supported||!!c?.locked;
  if ($('#save').hidden) {
    $('#hint').textContent=supported?'未知格式，已锁定。':'请安装支持通讯录的 Web CPS v2 固件后重新读取电台。';
    return;
  }
  $('#deleteEntry').hidden=!c;
  field('name',c?.name||'');
  if (c) {
    const refs=directoryReferences(project.data,key);
    const caption=document.createElement('small');
    caption.className='wide';
    caption.textContent=refs.length?'使用中 · '+refs.slice(0,5).join('、')+(refs.length>5?' 等 '+refs.length+' 项':''):'暂未关联';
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
    $('#hint').textContent='通话组请选择组呼并填写 TG 号。单呼填写对方 DMR ID。全呼固定为 16777215。';
    return;
  }
  const selected=new Set((c?.members||'').split(',').filter(Boolean).map(Number));
  const search=document.createElement('input'), box=document.createElement('div');
  search.className=box.className='wide';
  search.type='search';
  search.placeholder='搜索组呼名称或 TG 号';
  search.oninput=e=>{ e.stopPropagation(); for (const row of box.children)
    row.hidden=!row.textContent.toLowerCase().includes(search.value.trim().toLowerCase()); };
  box.id='members';
  $('#inputs').append(search,box);
  const available=new Map(directoryList(project.data,'C').filter(c=>c.kind==='1').map(c=>[c.i,c]));
  for (const i of new Set([...selected,...available.keys()])) {
    const label=document.createElement('label'), cb=document.createElement('input');
    cb.type='checkbox'; cb.value=i; cb.checked=selected.has(i);
    label.append(cb,available.has(i)?entryLabel(available.get(i)):'#'+i+' 无效成员，请取消勾选');
    box.append(label);
  }
  function count() {
    const n=box.querySelectorAll('input:checked').length;
    $('#hint').textContent='已选 '+n+' / 32 个组呼。请先在数字联系人中创建组呼。';
  }
  box.onchange=count;
  count();
}
function directoryChoice(k,value) {
  const contact=k==='contact', label=document.createElement('label'), el=document.createElement('select');
  label.className='wide';
  label.textContent=contact?'发射联系人 / 通话组':'接收组';
  el.name=k;
  const items=directoryList(project.data,contact?'C':'G').filter(c=>!c.locked);
  const search=document.createElement('input');
  search.type='search';
  search.placeholder=contact?'查找联系人、TG 或 ID':'查找接收组';
  function fill(current) {
    const query=search.value.trim().toLowerCase();
    el.replaceChildren();
    if (!contact) el.add(new Option('关闭','0'));
    else if (!current) el.add(new Option(items.length?'请选择联系人或通话组':'请先新建数字联系人',''));
    for (const c of items) if (String(c.i)===current || entryLabel(c).toLowerCase().includes(query))
      el.add(new Option(entryLabel(c),String(c.i)));
    el.value=current;
    if (el.selectedIndex<0) { el.add(new Option('#'+current+' · 未找到，请重新选择',current)); el.value=current; }
  }
  fill(value);
  if (items.length>12) {
    search.oninput=e=>{ e.stopPropagation(); fill(el.value); };
    label.append(search);
  }
  label.append(el);
  $('#inputs').append(label);
}

function editor(draft=null,drafts={}) {
  $('#deleteEntry').hidden=true;
  if (directoryPage()) return directoryEditor();
  const c=fields(project.data,key), isChannel=page==='channels';
  const locked=isChannel?c?.mode==='锁定':!c;
  $('#title').textContent=isChannel?(c?c.mode+' · 信道 ':'新建信道 ')+String(key).padStart(4,'0'):
    page==='settings'?'设备设置':page==='mdc'?'MDC1200':'APRS';
  $('#undo').disabled=!(key==='packet'?profileChanged():project.changes.has(key)) && !pending;
  $('#save').hidden=locked;
  $('#editor').classList.toggle('profile',!isChannel);
  $('#inputs').replaceChildren();
  $('#error').textContent='';
  if (locked) {
    $('#hint').textContent=isChannel?'此记录使用未支持的格式，仅保留原始数据。':'扩展区含未知数据或校验失败，已锁定并保留原始字节。';
    return;
  }
  if (isChannel) {
    const data=draft||c||defaults('FM');
    const selector=field('mode',data.mode);
    const native=c && ['AM','SSB'].includes(c.mode);
    if (native) {
      selector.add(new Option('保留原厂 '+c.mode,c.mode));
      selector.value=data.mode;
    }
    if (data.mode==='FM' && !('mdcEnabled' in data) && mdcMap(project.data) && channelModes(project.data))
      Object.assign(data,{mdcEnabled:'0',aprs:'0'});
    selector.onchange=()=>{
      const target=selector.value;
      const old={...data,...Object.fromEntries(new FormData($('form'))),mode:data.mode};
      if ('signal' in old) {
        old.mdcEnabled=old.signal==='1'?'1':'0';
        old.aprs=Number(old.signal)>=2?old.signal:'0';
        delete old.signal;
      }
      drafts[data.mode]=old;
      const next=drafts[target]||defaults(target);
      if (!drafts[target] && c && target==='DMR') next.contact='';
      for (const k of ['name','rx','tx','power','listen','skip']) next[k]=old[k];
      pending=true;
      editor(next,drafts);
      status();
    };
    if (native && data.mode===c.mode || c && data.mode!==c.mode) {
      const note=document.createElement('div');
      note.className='wide signal-info warning';
      note.textContent=data.mode===c.mode?
        '机身暂不支持 '+c.mode+' 解调。可保留原调制编辑基本信息，或切换为模拟 FM / 数字 DMR。':
        c.mode+' → '+data.mode+'。保留名称、收发频率、功率和收发权限。应用后原制式专属参数会清除。';
      $('#inputs').append(note);
    }
    for (const k of Object.keys(data)) {
      if (['contact','group'].includes(k) && project.data.length===FULL_SIZE) directoryChoice(k,data[k]);
      else if (!['mode','aprs','mdcEnabled'].includes(k)) field(k,data[k]);
      if (k==='listen' && 'mdcEnabled' in data) signalEditor(data);
    }
    const powers=powerMap(project.data);
    $('#hint').textContent=(powers?'全局功率为「'+options.userPower[powers.user]+'」，可在设备设置修改。超低档输出待实测。':'功率扩展区受保护，仅能设置原厂高低档。')+
      (data.mode==='FM'?'亚音可留空，或填写 88.5、D023N、D023I。'+
      ('mdcEnabled' in data?'':'信道数据扩展区未知或校验失败，已锁定。'):data.mode==='DMR'?'发射目标在数字联系人中管理。接收组只包含组呼。':'')+
      '名称最多 16 个英文字符或 8 个汉字。'+(!c?'新信道默认只收，不会自动加入区域。':'');
  } else {
    if (page==='settings' && project.edits.get('settings')?.compactPower==='1') c.compactPower='1';
    if (key==='packet') {
      if (page==='mdc') mdcEditor(c); else profileEditor(c);
      relatedChannels();
    }
    else deviceEditor(c);
    $('#hint').textContent=page==='settings'?'本机 DMR ID 范围 1–16776415。写入后重启电台生效。标注「保留原值」的项目在未修改时按原样写回。':
      page==='mdc'?'本机 ID 使用四位十六进制。请在 FM 信道选择 MDC1200，按 PTT 时发送 ID。':
      '呼号可加 -1 至 -15。短信最多 67 个可打印 ASCII 字符。位置由用户填写，不会自动定位或定时发射。';
  }
}
function render() {
  pending=false;
  for (const b of tabs) b.classList.toggle('active',b.dataset.page===page);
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
  if (directoryPage()) directoryTable();
  if (page==='channels') table();
  editor();
  status();
}
function show(next) {
  project=next;
  historyStack=[];
  page='channels';
  key=selected=firstSlot(false)||1;
  $('#search').value=$('#filter').value='';
  render();
}
let selected=1;
for (const b of tabs) b.onclick=()=>{
  if (!canLeave()) return;
  if (page==='channels') selected=key;
  page=b.dataset.page;
  if (directoryPage()) {
    $('#find').value=$('#kindFilter').value='';
    key=directoryType()+(entries()[0]?.i||1);
  } else key=page==='channels'?selected:page==='mdc'?'packet':page;
  render();
};
$('#add').onclick=()=>{ if (canLeave()) { key=firstSlot(true); render(); } };
$('#search').oninput=$('#filter').onchange=table;
$('form').oninput=()=>{ pending=true; $('#undo').disabled=false; status(); };
$('form').onsubmit=e=>{
  e.preventDefault();
  try {
    const p={...(key==='packet'?fields(project.data,key):{}),...Object.fromEntries(new FormData(e.target))};
    if (page==='groups') p.members=[...$('#members').querySelectorAll('input:checked')].map(el=>el.value).join(',');
    const coords=$('.coords');
    if (coords && (coords.children[0].value || coords.children[1].value))
      p.position=convertedPosition(coords,p.position);
    if (page==='channels') {
      if ('signal' in p) {
        p.mdcEnabled=p.signal==='1'?'1':'0';
        p.aprs=Number(p.signal)>=2?p.signal:'0';
        delete p.signal;
      }
    }
    for (const k of ['mdc','call','target','rt','tt','via1','via2']) if (k in p) p[k]=p[k].trim().toUpperCase();
    project.save(key,p);
    historyStack=[];
    render();
    notice('已应用到'+(project.demo?'示例':'本地')+'项目，尚未写入电台。');
  } catch (err) { $('#error').textContent=err.message; }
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
      project.save(key,current);
    } else project.save(key,null);
    historyStack=[];
  }
  render();
  notice('已还原当前项。');
};
$('#download').onclick=()=>{
  const a=document.createElement('a');
  a.href=URL.createObjectURL(new Blob([project.export()],{type:'application/json'}));
  a.download='DM-UV4R-'+(project.demo?'demo-':'')+Date.now()+'.json';
  a.click();
  setTimeout(()=>URL.revokeObjectURL(a.href),1000);
};
function replaceOK() {
  return canLeave() && (!project.edits.size || confirm('替换当前项目？未导出的修改将丢失。'));
}
$('#load').onclick=()=>{ if (replaceOK()) $('#file').click(); };
$('#file').onchange=async e=>{
  const file=e.target.files[0];
  e.target.value='';
  if (!file) return;
  try {
    check(file.size<=4000000,'文件过大');
    const next=Project.open(await file.text()).withDirectory(radio?.snapshot);
    check(!radio?.ready || same(next.base,radio.snapshot),'项目与电台原始数据不符，已拒绝加载');
    show(next);
    notice(project.demo?intro:'已打开项目。写入前须连接并读取原电台，比对项目基准。');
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
    const message=err.name==='NotFoundError'?'未选择串口。':err.message;
    const hint=reconnect?' 若电台已在等待连接，请先保留本地修改，再双击 web-cps/reconnect.command 重连编程线。':'';
    notice(prefix+(started?'部分数据可能已写入，请重启后重新读取核对。':'')+message+hint,true);
  } finally {
    busy=false;
    $('main').inert=$('header').inert=false;
    status();
  }
}
$('#close').onclick=()=>run(async()=>{ await disconnect(); if (page==='maintenance') renderMaintenance(); notice('连接已断开，本地项目已保留。'); });
$('#read').onclick=()=>run(async()=>{
  check(localPort || navigator.serial,'此环境无法使用 Web Serial，请用桌面 Chrome 或 Edge 在 localhost 打开。');
  if (!canLeave()) return;
  if (!radio) {
    if (localPort) {
      const path=$('#adapter').value;
      check(path,'请先选择串口');
      radio=new LocalRadio(path);
    } else {
      const port=await navigator.serial.requestPort({});
      const adapter=adapterName(port.getInfo());
      radio=new Radio(port);
      radio.adapter=adapter;
    }
    notice(radio.adapter+' · 正在确认电台型号和写入权限…');
    await radio.open();
  }
  const result=await radio.readAll(report);
  if (project.edits.size && !project.demo) {
    const upgraded=project.withDirectory(result.base);
    if (upgraded!==project) show(upgraded);
  }
  if (project.edits.size && !project.demo && same(project.base,result.base)) {
    notice('电台数据与项目基准一致，已保留本地修改。');
    return;
  }
  if (project.edits.size && !confirm('电台数据与当前项目不同。放弃本地修改，打开读取结果？')) {
    notice('已保留本地项目，请导出后再重新读取。');
    return;
  }
  show(result);
  notice(radio.writable?'已读取电台。修改后请先应用到项目，再写入电台。':'已读取电台，当前为电脑备份模式，仅可导出和离线编辑。');
});
$('#write').onclick=()=>{
  try { checkPackets(project); validateDirectory(project); } catch (err) { notice(err.message,true); return; }
  const lines=[];
  if (project.origins.size) lines.push('分区和开机信道仍按原编号引用，写入后请核对。');
  if (project.edits.has('packet')) lines.push('通信参数由相应模式的信道共享。');
  for (const [k,v] of project.edits) {
    const old=isDirectory(k)?entry(project.base,k):fields(project.base,k);
    if (v.deleted) { lines.push('删除 '+(typeof k==='number'?'信道 '+k:k)+' · '+(old?.name||'未命名')); continue; }
    if (project.origins.has(k)) lines.push('信道 '+k+' ← '+(project.origins.get(k)||'新建'));
    if (isDirectory(k)) lines.push((k[0]==='C'?'数字联系人 ':'接收组 ')+k.slice(1));
    else lines.push(typeof k==='number'?'信道 '+k+' · '+v.mode:k==='packet'?'MDC / APRS':'设备设置');
    for (const [f,x] of Object.entries(v)) if (old?.[f]!==x) {
      const fmt=y=>options[f]?.[y]??(y||'—');
      lines.push('  '+(f==='name' && isDirectory(k)?'名称':labels[f])+'  '+fmt(old?.[f])+' → '+fmt(x));
    }
  }
  $('pre').textContent=lines.join('\n');
  $('dialog').showModal();
};
$('#cancel').onclick=()=>$('dialog').close();
$('#confirm').onclick=()=>{
  $('dialog').close();
  run(async()=>{
    await radio.program(project,report);
    await disconnect();
    show(new Project(project.data));
    notice('写入完成，所有修改扇区回读一致。请重启电台。');
  });
};
window.onbeforeunload=e=>{
  if (busy || pending || project.edits.size) { e.preventDefault(); e.returnValue=true; }
};
window.addEventListener('pagehide',()=>{
  if (localPort && radio && !busy) disconnect().catch(()=>{});
});
  if (typeof initMaintenanceInputs==='function') initMaintenanceInputs();
show(project);
notice(intro);
async function refreshPorts(auto=false) {
  const select=$('#adapter'), previous=select.value;
  select.replaceChildren(new Option('正在查找串口…',''));
  $('#refreshPorts').disabled=true;
  status();
  try {
    const response=await fetch('ports');
    check(response.ok,'请重启本机 CPS 服务以加载串口选择功能。');
    const {ports,fixed}=await response.json();
    select.replaceChildren(new Option(ports.length?'请选择串口':'未找到串口',''));
    for (const path of ports) select.add(new Option(path,path));
    select.value=fixed || (ports.includes(previous)?previous:'');
    status();
    if (page==='maintenance') renderMaintenance();
    if (auto && fixed) $('#read').click();
  } catch (err) {
    select.replaceChildren(new Option('串口列表不可用',''));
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

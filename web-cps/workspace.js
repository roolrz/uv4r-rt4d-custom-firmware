'use strict';
// Channel workspace. Keep storage and transport in the shared project and radio layers.

function firstSlot(empty) {
  for (let i=1;i<=CAPACITY;i++) if (blank(record(project.data,i))===empty) return i;
}
let activeZone='';
function zoneNavigation() {
  const nav=$('#zoneNav'), scroll=nav.scrollTop;
  nav.replaceChildren();
  if (!hasZones(project.data)) return;
  for (const zone of directoryList(project.data,'Z')) {
    if (zone.locked || !zone.members) continue;
    const id='Z'+zone.i, members=zone.members.split(',').map(Number);
    const button=document.createElement('button');
    button.dataset.zone=id;
    button.textContent=zone.name||id;
    button.title=id+' · '+zone.name;
    button.classList.toggle('active',activeZone===id);
    button.onclick=()=>{
      if (!canLeave()) return;
      page='channels';
      activeZone=id;
      $('#search').value=$('#filter').value='';
      key=members.find(i=>!blank(record(project.data,i)))||members[0];
      render();
      $('#list .scroll').scrollTop=0;
    };
    zoneDrop(button,id);
    nav.append(button);
  }
  nav.scrollTop=scroll;
}
function table() {
  const q=$('#search').value.toLowerCase().trim(), type=$('#filter').value;
  const body=$('tbody');
  body.replaceChildren();
  const map=mdcMap(project.data), powers=powerMap(project.data), modes=channelModes(project.data);
  const zone=activeZone && entry(project.data,activeZone);
  $('#listTitle').textContent=zone?(zone.name||activeZone):t('信道','Channels');
  const slots=zone?zone.members.split(',').map(Number):Array.from({length:CAPACITY},(_,i)=>i+1);
  let count=0;
  for (const i of slots) {
    const c=fields(project.data,i,map,powers,modes);
    if (!c) continue;
    count++;
    const number=String(i).padStart(4,'0');
    const signal=c.mdcEnabled==='1'?'MDC':options.aprs[c.aprs]||'';
    if (type && type!==c.mode && !signal.startsWith(type)) continue;
    const target=c.mode==='DMR' && hasDirectory(project.data) && +c.contact<=limits.C ?
      entry(project.data,'C'+c.contact):null;
    const destination=target && !target.locked ? ['ID ','TG ',t('全呼 ','All ')][target.kind]+target.number:'';
    if (![number,c.name,c.rx,c.tx,c.mode,c.ysfCall,c.myCall,c.urCall,c.radioId,c.targetId,c.nac,c.ran,c.can,signal,target?.name,destination].join(' ').toLowerCase().includes(q)) continue;
    const row=body.insertRow();
    row.dataset.slot=i;
    row.draggable=editableModes.includes(c.mode);
    row.ondragstart=e=>{
      if (pending || draftsByItem.size || !row.draggable) { e.preventDefault(); return; }
      moving=picked.has(i)?[...picked]:[i];
      e.dataTransfer.effectAllowed='copyMove';
      e.dataTransfer.setData('application/x-uv4r-slots',moving.join(','));
    };
    row.ondragend=()=>{ moving=[]; };
    if (activeZone && !q && !type) zoneDrop(row,activeZone,i);
    row.tabIndex=0;
    row.classList.toggle('selected',key===i);
    row.classList.toggle('modified',project.edits.has(i));
    row.onclick=()=>{
      if (key===i || !canLeave()) return;
      key=i;
      render();
      $('tr.selected')?.focus({preventScroll:true});
    };
    row.ondblclick=e=>{ if (e.target.tagName==='TD') editCell(row,e.target.cellIndex); };
    row.onkeydown=e=>{
      if (e.target!==row) return;
      if (e.key==='Enter') row.click();
      if (e.key==='F2') { row.click(); editCell($('tr.selected'),1); }
      if (e.key!=='ArrowDown' && e.key!=='ArrowUp') return;
      e.preventDefault();
      const next=e.key==='ArrowDown'?row.nextElementSibling:row.previousElementSibling;
      if (next) {
        next.click();
        $('tr.selected')?.focus();
      }
    };
    const tag=document.createElement('span');
    tag.className=c.mode;
    tag.textContent=c.mode==='DSTAR'?'D-STAR':c.mode==='锁定'?t('锁定','Locked'):c.mode;
    const cellNumber=row.insertCell();
    if (editableModes.includes(c.mode)) {
      const pick=document.createElement('input');
      pick.type='checkbox';
      pick.value=i;
      pick.setAttribute('aria-label',t('选择信道 ','Select channel ')+number);
      pick.checked=picked.has(i);
      pick.onclick=e=>e.stopPropagation();
      pick.onchange=()=>{ if (pick.checked) picked.add(i); else picked.delete(i); updateSelection(); };
      cellNumber.append(pick);
    }
    cellNumber.append(number);
    const name=row.insertCell();
    name.textContent=c.name||'—';
    if (dvMode(c.mode)) {
      const info=document.createElement('small');
      info.className='dmr-info';
      info.textContent=c.myCall?(c.mode==='M17'?'CAN '+c.can+' · ':'')+c.myCall+' → '+c.urCall:
        (c.mode==='NXDN'?'RAN '+c.ran:'NAC '+c.nac)+' · '+(c.individual==='1'?'ID ':'TG ')+c.targetId+' · '+c.radioId;
      name.append(info);
    }
    if (c.mode==='YSF') {
      const info=document.createElement('small');
      info.className='dmr-info';
      info.textContent=(c.rx===c.tx?'DN':t('DN 中继','DN RPT'))+' · DG-ID RX '+c.rxDgid.padStart(2,'0')+' / TX '+c.txDgid.padStart(2,'0')+(c.ysfCall?' · '+c.ysfCall:'');
      name.append(info);
    }
    if (c.mode==='DMR') {
      const info=document.createElement('small');
      info.className='dmr-info';
      info.textContent=(destination||t('联系人 #','Contact #')+c.contact)+' · CC'+c.color+' · TS'+c.slot;
      name.append(info);
    }
    const cell=row.insertCell();
    cell.append(tag);
    if (signal && signal!==options.aprs[0]) {
      const badge=document.createElement('small');
      badge.className='signal';
      badge.textContent=signal;
      cell.append(badge);
    }
    const rxCell=row.insertCell();
    rxCell.textContent=c.rx||'—';
    row.insertCell().textContent=c.tx||'—';
    row.insertCell().textContent=!c.tx?'—':c.listen==='1'?t('只收','RX Only'):c.power==='3'?t('全局·','Global·')+options.userPower[powers.user]:options.power[c.power];
  }
  const seen=new Map();
  for (const row of body.rows) {
    const cell=row.cells[3], freq=cell.textContent;
    if (freq==='—') continue;
    if (seen.has(freq)) {
      for (const match of [seen.get(freq),cell]) {
        match.classList.add('sharedRx');
        match.title=t('当前列表有其他信道使用相同接收频率','RX frequency shared by other visible channels');
      }
    } else seen.set(freq,cell);
  }
  $('#count').textContent=body.rows.length+' / '+(zone || q || type?count:CAPACITY);
  $('#empty').hidden=!!body.rows.length;
  $('#add').disabled=!firstSlot(true);
  $('#duplicate').disabled=$('#add').disabled || !editableModes.includes(channel(record(project.data,key))?.mode) || !$('tr.selected');
  organize();
  updateSelection();
}


function organize() {
  const row=$('tr.selected');
  const slot=r=>Number(r?.dataset.slot);
  const movable=i=>i && channel(record(project.data,i))?.mode!=='锁定';
  const ok=row && movable(key);
  const filtered=!!($('#search').value.trim() || $('#filter').value);
  $('#up').hidden=$('#down').hidden=$('#organize small').hidden=filtered;
  $('#remove').hidden=!!activeZone;
  for (const [id,arrow,label,neighbor] of [
    ['up','↑',t('上移','Up'),row?.previousElementSibling],
    ['down','↓',t('下移','Down'),row?.nextElementSibling]
  ]) {
    const button=$('#'+id);
    button.textContent=activeZone?arrow+' '+label:t(...STATIC_TEXT['btn.'+id]);
    button.disabled=filtered || (activeZone?!neighbor:!ok || !movable(slot(neighbor)));
  }
  $('#organize small').textContent=activeZone?t('仅调整当前区域顺序','Reorder within this zone only'):t(...STATIC_TEXT['list.organizeNote']);
  $('#remove').disabled=!ok;

}
function rearrange(step) {
  if (!finishEditing()) return;
  const row=$('tr.selected');
  if (!row || (activeZone && !step) || (step && !(step<0?row.previousElementSibling:row.nextElementSibling))) return;
  const to=step?Number((step<0?row.previousElementSibling:row.nextElementSibling).dataset.slot):0;
  if (!to && !confirm(t('删除信道 '+key+'「'+channel(record(project.data,key)).name+'」？此编号将留空，区域仍引用原编号。','Delete channel '+key+' "'+channel(record(project.data,key)).name+'"? The slot will become empty; zones still reference original slots.'))) return;
  try {
    if (activeZone) {
      const zone=entry(project.data,activeZone);
      const slots=zone.members.split(',').map(Number);
      const from=slots.indexOf(key), dest=slots.indexOf(to);
      check(from>=0 && dest>=0,t('请先修复区域成员','Check zone members first'));

      [slots[from],slots[dest]]=[slots[dest],slots[from]];
      changeItem(activeZone,{...zone,members:slots.join(',')});
      render();
      $('tr.selected')?.scrollIntoView({block:'nearest'});
      notice(t('已调整区域顺序，信道编号不变。尚未写入电台。','Zone reordered. Channel slots unchanged. Not yet written to radio.'));
      return;
    }
    const next=project.rearrange(key,to);
    commit(next);
    picked.clear();
    key=to||Number((row.nextElementSibling||row.previousElementSibling)?.dataset.slot)||firstSlot(false)||1;
    render();
    $('tr.selected')?.scrollIntoView({block:'nearest'});
    notice((to?t('已交换信道编号。','Channel slots swapped. '):t('已清空该信道。','Channel deleted. '))+t('区域和开机记忆仍按原编号引用。尚未写入电台。','Zones and boot memory still reference original slots. Not yet written to radio.'));
  } catch(err) { notice(err.message,true); }
}

function openTalkgroup(select) {
  const dialog=$('#talkgroup'), form=$('#tgForm');
  form.reset();
  $('#tgError').textContent='';
  $('#tgCancel').onclick=()=>dialog.close();
  form.onsubmit=e=>{
    e.preventDefault();
    try {
      const name=form.elements.alias.value.trim(), number=form.elements.number.value;
      const id=integer(number,1,16776415);
      let slot=0;
      for (let i=1;i<=limits.C;i++) {
        const c=entry(project.data,'C'+i);
        if (!slot && !c && blank(entryBytes(project.base,'C'+i))) slot=i;
        check(c?.kind!=='1' || +c.number!==id,t('该通话组已存在，请选择 #'+i,'Talkgroup already exists. Select #'+i));
      }
      check(slot,t('没有空闲联系人槽位','No free contact slots'));
      changeItem('C'+slot,{name,number,kind:'1'});
      dialog.close();
      select({...entry(project.data,'C'+slot),i:slot});
      notice(t('通话组已加入项目。请应用信道以保存发射目标。','Talkgroup added to project. Apply the channel to save its TX target.'));
    } catch (err) { $('#tgError').textContent=err.message; }
  };
  dialog.showModal();
}

// Explicit opt-in linking keeps imported split frequencies untouched.
function duplexEditor(linkSimplex=false) {
  const {rx,tx}=$('form').elements;
  const mode=document.createElement('select'), offset=document.createElement('input');
  mode.id='duplex';
  offset.id='offset';
  offset.inputMode='decimal';
  for (const [value,text] of [
    ['split',t('独立收发','Split')],['simplex',t('同频','Simplex')],
    ['-',t('− 负差','− Shift')],['+',t('+ 正差','+ Shift')]
  ]) mode.add(new Option(text,value));
  function showDifference() {
    const delta=Math.round(+tx.value*100000)-Math.round(+rx.value*100000);
    offset.value=rx.value && tx.value && Number.isFinite(delta)?(Math.abs(delta)/100000).toFixed(5):'';
  }
  showDifference();
  offset.disabled=true;
  for (const [control,title] of [[mode,t('频率联动','Duplex')],[offset,t('频差 · MHz','Offset · MHz')]]) {
    const label=document.createElement('label');
    label.append(title,control);
    $('#inputs').append(label);
  }
  function sync() {
    const shift=mode.value==='-' || mode.value==='+';
    offset.disabled=!shift;
    offset.setCustomValidity('');
    tx.readOnly=mode.value!=='split';
    if (!tx.readOnly) return showDifference();
    if (!shift) offset.value='0.00000';
    tx.value='';
    if (shift && (!/^\d{1,3}(\.\d{1,5})?$/.test(offset.value) || +offset.value<=0)) {
      offset.setCustomValidity(t('请输入正频差，最多五位小数','Enter a positive offset with up to five decimals'));
      return;
    }
    try {
      const step=shift?Math.round(+offset.value*100000)*(mode.value==='-'?-1:1):0;
      tx.value=((frequency(rx.value)+step)/100000).toFixed(5);
    } catch { /* The normal form validator reports malformed RX. */ }
  }
  mode.onchange=offset.oninput=rx.oninput=sync;
  tx.oninput=showDifference;
  if (linkSimplex && +rx.value===+tx.value) {
    mode.value='simplex';
    sync();
  }
}

function newChannel(copy) {
  if (!finishEditing()) return;
  const slot=firstSlot(true);
  if (!slot) return;
  const draft=copy?fields(project.data,key):null;
  $('#search').value=$('#filter').value='';
  key=slot;
  render();
  if (draft) {
    if (['2','3'].includes(draft.aprs)) draft.aprs='4';
    pending=true;
    editor({...draft,listen:'1'});
    status();
    notice(t('已复制到新信道草稿，默认只收。请核对参数并应用。','Copied to an RX-only draft. Review and apply.'));
  }
  $('form').elements.name.focus();
}

function initChannelWorkspace() {
  $('#up').onclick=()=>rearrange(-1);
  $('#down').onclick=()=>rearrange(1);
  $('#remove').onclick=()=>rearrange(0);
  $('#add').onclick=()=>newChannel(false);
  $('#duplicate').onclick=()=>newChannel(true);
  $('#search').oninput=$('#filter').onchange=table;
}

// The table and side panel share a single validation and history path.
function editCell(row,col) {
  const field=({1:'name',3:'rx',4:'tx'})[col];
  if (!field || !row || +row.dataset.slot!==key || pending) return;
  const target=$('#edit').elements.namedItem(field);
  if (!target || target.readOnly) return;
  const cell=row.cells[col], input=document.createElement('input');
  const initial=target.value;
  input.value=initial;
  input.className='cellEdit';
  input.setAttribute('aria-label',labels[field]);
  cell.replaceChildren(input);
  input.onclick=e=>e.stopPropagation();
  input.oninput=()=>{
    target.value=input.value;
    target.dispatchEvent(new Event('input',{bubbles:true}));
  };
  input.onkeydown=e=>{
    if (e.isComposing) return;
    if (e.key==='Escape') {
      input.onblur=null;
      render();
      $('tr.selected')?.focus();
    } else if (e.key==='Enter') {
      e.preventDefault();
      input.blur();
    }
  };
  input.onblur=()=>{
    if (!input.isConnected) return;
    if (pending && !applyForm()) {
      target.focus();
      return;
    }
    render();
    $('tr.selected')?.focus({preventScroll:true});
  };
  input.focus();
  input.select();
}

let moving=[];
function zoneDrop(el,zone,before) {
  el.ondragover=e=>{
    if (!moving.length || (before && moving.includes(before))) return;
    e.preventDefault();
    e.dataTransfer.dropEffect=before?'move':'copy';
    el.classList.add('dropHere');
  };
  el.ondragleave=()=>el.classList.remove('dropHere');
  el.ondrop=e=>{
    el.classList.remove('dropHere');
    if (!moving.length) return;
    e.preventDefault();
    const slots=moving;
    moving=[];
    if (before && slots.includes(before)) return;
    try {
      const next=project.fork();
      if (before) {
        const z=entry(next.data,zone);
        const ordered=z.members.split(',').map(Number);
        const rest=ordered.filter(i=>!slots.includes(i));
        rest.splice(rest.indexOf(before),0,...ordered.filter(i=>slots.includes(i)));
        next.save(zone,{...z,members:rest.join(',')});
      } else addMembers(next,zone,slots);
      commit(next);
      render();
      notice(t('已更新区域 ','Updated zone ')+zone);
    } catch (err) { notice(err.message,true); }
  };
}

'use strict';

const csvColumns=['channel','name','mode','rx','tx','power','listen','skip','narrow','rt','tt','mdcEnabled','aprs','slot','color','contact','group','id','ysfCall','rxDgid','txDgid','txTimeout','ran','nac','radioId','targetId','individual','myCall','urCall','can'];
function visibleSlots() {
  return [...document.querySelectorAll('#list tbody input')].map(el=>+el.value);
}
function updateSelection() {
  const visible=new Set(visibleSlots());
  for (const i of picked) if (!visible.has(i)) picked.delete(i);
  const all=$('#pickAll');
  all.setAttribute('aria-label',t('全选可编辑信道','Select visible editable channels'));
  all.checked=!!visible.size && picked.size===visible.size;
  all.indeterminate=!!picked.size && !all.checked;
  all.disabled=!visible.size;
  $('#batch').disabled=!picked.size;
  $('#batch').textContent=t('批量编辑','Batch edit')+(picked.size?' ('+picked.size+')':'');
  $('#csvOut').disabled=!visible.size;
  $('#csvOut').title=picked.size?t('导出所选信道','Export selection'):t('导出当前可编辑信道','Export visible editable channels');
}
function csvFor(slots) {
  const quote=x=>'"'+String(x??'').replaceAll('"','""')+'"';
  const rows=[csvColumns.join(',')];
  const map=mdcMap(project.data), powers=powerMap(project.data), modes=channelModes(project.data);
  for (const channel of slots) {
    const c={channel,...fields(project.data,channel,map,powers,modes)};
    // Escape spreadsheet formulas and literal leading apostrophes reversibly.
    if (/^\s*[=+@'-]/.test(c.name)) c.name="'"+c.name;
    for (const k of ['ysfCall','myCall','urCall']) if (/^[-@]/.test(c[k]||'')) c[k]="'"+c[k];
    rows.push(csvColumns.map(k=>quote(c[k])).join(','));
  }
  return rows.join('\r\n');
}
function parseCSV(text) {
  check(text.length<=1000000,t('CSV 太大','CSV too large'));
  const rows=[];
  let row=[], value='', quoted=false, closed=false;
  text=text.replace(/^\uFEFF/,'').replace(/\r\n?/g,'\n')+'\n';
  const malformed=t('CSV 引号或列数不正确','Invalid CSV quotes or column count');
  for (let i=0;i<text.length;i++) {
    const ch=text[i];
    if (quoted) {
      if (ch!=='"') value+=ch;
      else if (text[i+1]==='"') { value+='"'; i++; }
      else { quoted=false; closed=true; }
    } else if (ch===',' || ch==='\n') {
      row.push(value);
      check(row.length<=csvColumns.length,malformed);
      value=''; closed=false;
      if (ch==='\n') {
        if (row.length>1 || row[0]) rows.push(row);
        row=[];
        check(rows.length<=CAPACITY+1,t('最多 1024 条','Max 1024 channels'));
      }
    } else {
      check(!closed,malformed);
      if (ch==='"') { check(!value,malformed); quoted=true; }
      else value+=ch;
    }
  }
  check(!quoted && rows.length>1,malformed);
  const header=rows.shift().map(k=>k.trim());
  check(header.every(k=>csvColumns.includes(k)) && new Set(header).size===header.length &&
    ['name','mode','rx'].every(k=>header.includes(k)),t('列名错误。必需 name, mode, rx','Invalid columns. Require name, mode, rx'));
  return rows.map(r=>{
    check(r.length===header.length,malformed);
    return Object.fromEntries(header.map((k,i)=>[k,k==='name'?r[i]:r[i].trim()]));
  });
}
function csvProject(text,replace) {
  const rows=parseCSV(text), next=project.fork(), used=new Set();
  let empty=1;
  for (const [n,row] of rows.entries()) {
    try {
      check(editableModes.includes(row.mode),t('不支持的信道模式','Unsupported channel mode'));
      if (!replace) while (empty<=CAPACITY && !blank(record(next.data,empty))) empty++;
      const slot=replace?integer(row.channel,1,CAPACITY):empty++;
      check(slot<=CAPACITY && !used.has(slot),t('空槽不足或编号重复','No free slot or duplicate slot'));
      used.add(slot);
      const old=fields(next.data,slot);
      check(!old || editableModes.includes(old.mode),t('该槽位受保护','Protected slot'));
      const c={...defaults(row.mode),...(old?.mode===row.mode?old:{})};
      if (old?.txTimeout!==undefined) c.txTimeout=old.txTimeout;
      if (row.mode==='FM' && mdcMap(next.data) && channelModes(next.data)) {
        c.mdcEnabled??='0'; c.aprs??='0';
      }
      for (const [k,v] of Object.entries(row)) {
        if (k==='channel' || (k==='txTimeout' && !v)) continue;
        if (Object.hasOwn(c,k)) c[k]=v;
        else check(!v,t('不适用的参数 ','Unsupported field ')+k);
      }
      if (c.mode==='DMR' && old?.mode!=='DMR') check(row.contact,t('需要联系人编号','Contact required'));
      if (/^'\s*[=+@'-]/.test(c.name)) c.name=c.name.slice(1);
      for (const k of ['ysfCall','myCall','urCall']) if (/^'[-@]/.test(c[k]||'')) c[k]=c[k].slice(1);
      if (!row.tx) c.tx=c.rx;
      if (!replace || !row.listen) c.listen='1';
      if (!replace && ['2','3'].includes(c.aprs)) c.aprs='4';
      frequency(c.rx); frequency(c.tx);
      next.save(slot,c);
    } catch (e) { throw Error(t('记录 ','Record ')+(n+1)+' · '+e.message); }
  }
  checkPackets(next);
  validateDirectory(next);
  return {next,slots:[...used]};
}
function batchFields(slots) {
  const root=$('#batchFields');
  root.replaceChildren();
  const bits=mdcMap(project.data), map=channelModes(project.data);
  const modes=new Set(slots.map(i=>fields(project.data,i,bits,null,map).mode));
  function choice(k,title,values) {
    const label=document.createElement('label'), select=document.createElement('select');
    select.name=k;
    select.add(new Option(t('保持不变','Unchanged'),''));
    for (const [v,text] of Object.entries(values)) select.add(new Option(text,v));
    label.append(title,select);
    root.append(label);
  }
  for (const k of ['power','txTimeout','skip','listen']) choice(k,labels[k],options[k]);
  if (modes.has('FM')) {
    choice('narrow','FM · '+labels.narrow,options.narrow);
    for (const k of ['rt','tt']) {
      const label=document.createElement('label'), el=document.createElement('input');
      el.name=k;
      el.placeholder=t('留空不改，0 清除','Blank keeps, 0 clears');
      label.append('FM · '+labels[k],el);
      root.append(label);
    }
  }
  if (modes.has('YSF')) {
    for (const k of ['ysfCall','rxDgid','txDgid']) {
      const label=document.createElement('label'), el=document.createElement('input');
      el.name=k;
      el.maxLength=k==='ysfCall'?10:2;
      el.placeholder=t('留空不改','Blank keeps current');
      label.append(labels[k],el);
      root.append(label);
    }
  }
  const dvFields=new Set([...modes].filter(dvMode).flatMap(mode=>Object.keys(dvDefaults[mode])));
  for (const k of dvFields) {
    if (k==='individual') { choice(k,'NXDN · '+labels[k],options[k]); continue; }
    const label=document.createElement('label'),el=document.createElement('input');
    el.name=k;
    el.placeholder=t('留空不改','Blank keeps current');
    label.append(labels[k],el);
    root.append(label);
  }
  if (modes.has('DMR')) {
    choice('slot','DMR · '+labels.slot,options.slot);
    choice('color','DMR · '+labels.color,Array.from({length:16},(_,i)=>String(i)));
  }
  if (hasZones(project.data)) {
    const zones=directoryList(project.data,'Z').filter(z=>!z.locked);
    choice('zone',t('加入区域','Add to zone'),Object.fromEntries(zones.map(z=>['Z'+z.i,'Z'+z.i+' '+z.name])));
  }
}
function addMembers(next,zone,slots) {
  const z=entry(next.data,zone);
  check(z && !z.locked,t('区域不可用','Zone unavailable'));
  const members=new Set(z.members.split(',').filter(Boolean).map(Number));
  slots.forEach(i=>members.add(i));
  next.save(zone,{...z,members:[...members].join(',')});
}
function batchProject(slots,patch) {
  const next=project.fork();
  for (const i of slots) {
    const c=fields(next.data,i);
    for (const [k,v] of Object.entries(patch)) {
      if (!v || !Object.hasOwn(c,k)) continue;
      c[k]=['rt','tt'].includes(k)?(v==='0'?'':v.trim().toUpperCase()):v;
    }
    next.save(i,c);
  }
  if (patch.zone) addMembers(next,patch.zone,slots);
  checkPackets(next);
  validateDirectory(next);
  return next;
}
function openMulti(csv) {
  if (!finishEditing()) return;
  const slots=[...picked];
  const dialog=$('#multi'), form=$('#multiForm');
  form.reset();
  $('#multiTitle').textContent=csv?t('导入信道 CSV','Import channels'):t('批量编辑','Batch edit')+' · '+slots.length;
  $('#multiError').textContent='';
  $('#csvFields').hidden=!csv;
  $('#batchFields').hidden=csv;
  if (csv) $('#csvText').placeholder='name,mode,rx,tx\nRepeater,FM,439.500,434.500';
  else batchFields(slots);
  form.onsubmit=e=>{
    e.preventDefault();
    try {
      const result=csv?csvProject($('#csvText').value,$('#replaceSlots').checked):
        {next:batchProject(slots,Object.fromEntries(new FormData(form))),slots};
      check(!same(result.next.data,project.data),t('没有变化','No changes'));
      if (csv && $('#replaceSlots').checked && !confirm(t('按编号写入本地项目，可能覆盖现有信道。','Replace matching slots in local project?'))) return;
      commit(result.next);
      if (csv) {
        activeZone='';
        $('#search').value=$('#filter').value='';
      }
      key=result.slots[0];
      picked.clear();
      dialog.close();
      render();
      $('tr.selected')?.scrollIntoView({block:'nearest'});
      notice(t('已处理信道，尚未写入电台。','Updated in project only. ')+result.slots.length);
    } catch (err) { $('#multiError').textContent=err.message; }
  };
  dialog.showModal();
}
function initBulk() {
  function gridEvent(e) {
    return page==='channels' && !busy && !$('dialog[open]') && e.clipboardData &&
      !e.target.closest('textarea,select,[contenteditable],input:not([type=checkbox])');
  }
  document.addEventListener('copy',e=>{
    if (!gridEvent(e) || !getSelection().isCollapsed || pending || draftsByItem.size) return;
    const slots=picked.size?[...picked]:visibleSlots().filter(i=>i===key);
    if (!slots.length) return;
    e.preventDefault();
    e.clipboardData.setData('text/plain',csvFor(slots));
    notice(t('已复制信道 ','Copied channels ')+slots.length);
  });
  document.addEventListener('paste',e=>{
    if (!gridEvent(e)) return;
    const csv=e.clipboardData.getData('text/plain');
    if (!csv.startsWith('channel,name,mode,rx,')) return;
    e.preventDefault();
    openMulti(true);
    if ($('#multi').open) $('#csvText').value=csv;
  });
  $('#pickAll').onchange=e=>{
    picked.clear();
    for (const el of document.querySelectorAll('#list tbody input')) {
      el.checked=e.target.checked;
      if (el.checked) picked.add(+el.value);
    }
    updateSelection();
  };
  $('#batch').onclick=()=>openMulti(false);
  $('#multiCancel').onclick=()=>$('#multi').close();
  $('#csvIn').onclick=()=>openMulti(true);
  $('#csvFile').onchange=async e=>{
    const file=e.target.files[0];
    if (!file) return;
    $('#csvText').value='';
    try {
      check(file.size<=1000000,t('文件过大','File too large'));
      const text=new TextDecoder('utf-8',{fatal:true}).decode(await file.arrayBuffer());
      if (file===e.target.files[0]) $('#csvText').value=text;
    } catch { $('#multiError').textContent=t('请使用 1 MB 以内的 UTF-8 CSV','Use UTF-8 CSV up to 1 MB'); }
  };
  $('#csvOut').onclick=()=>{
    if (!finishEditing()) return;
    const slots=picked.size?[...picked]:visibleSlots();
    if (!slots.length) return;
    const a=document.createElement('a');
    a.href=URL.createObjectURL(new Blob(['\uFEFF',csvFor(slots)],{type:'text/csv;charset=utf-8'}));
    a.download='DM-UV4R-channels.csv';
    a.click();
    setTimeout(()=>URL.revokeObjectURL(a.href),1000);
  };
}

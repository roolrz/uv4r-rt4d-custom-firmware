'use strict';

// Every operation edits an isolated working copy. Snapshots share the immutable
// baseline, channel layout and unchanged field records, never mutable buffers.
const past=[], future=[], draftsByItem=new Map(), picked=new Set();
function resetEditing() {
  past.length=future.length=0;
  draftsByItem.clear();
  picked.clear();
}
function snapshot() { return {project,page,key,activeZone}; }
function commit(next) {
  if (same(next.data,project.data) && !next.origins.size && !project.origins.size) return;
  past.push(snapshot());
  if (past.length>30) past.shift();
  future.length=0;
  project=next;
}
function changeItem(k,value,validate=false) {
  const next=project.fork();
  next.save(k,value);
  if (validate) validateDirectory(next);
  commit(next);
}
function travel(from,to) {
  if (busy || !from.length || !finishEditing()) return;
  if (!from.length) return;
  to.push(snapshot());
  ({project,page,key,activeZone}=from.pop());
  picked.clear();
  $('#search').value=$('#filter').value=$('#find').value=$('#kindFilter').value='';
  render();
  $('tr.selected')?.scrollIntoView({block:'nearest'});
  notice(from===past?t('已撤销','Undone'):t('已重做','Redone'));
}
function draftId() { return page+'/'+key; }
function editingStatus() {
  $('#revert').disabled=!past.length || busy || pending || !!draftsByItem.size;
  $('#redo').disabled=!future.length || busy || pending || !!draftsByItem.size;
  const jump=$('#draftJump');
  jump.hidden=!draftsByItem.size;
  jump.textContent=t('待修正 ','Fix drafts ')+draftsByItem.size;
}
function finishEditing() {
  if (pending) {
    if (!$('#edit').reportValidity() || !applyForm()) return false;
    render();
  }
  if (!draftsByItem.size) return true;
  notice(t('请先修正或还原草稿。','Fix or revert drafts first.'),true);
  return false;
}
function canLeave() {
  if (!pending) return true;
  const form=$('#edit');
  if (form.checkValidity() && applyForm()) {
    notice(t('修改已存入本地项目，尚未写入电台。','Saved in project. Radio unchanged.'));
    return true;
  }
  const values=Object.fromEntries(new FormData(form));
  const members=[...form.querySelectorAll('#members input:checked')].map(el=>el.value);
  const coords=[...form.querySelectorAll('.coords input')].map(el=>el.value);
  draftsByItem.set(draftId(),{page,key,values,members,coords,duplex:$('#duplex')?.value,
    offset:$('#offset')?.value,error:$('#error').textContent||$('#offset')?.validationMessage});
  notice(t('已保留未完成的草稿，点击「待修正」返回。','Incomplete draft retained. Use Fix drafts to return.'),true);
  return true;
}
function restoreDraft() {
  const d=draftsByItem.get(draftId());
  if (!d) return;
  const form=$('#edit');
  if (page==='channels' && form.elements.mode.value!==d.values.mode) {
    form.elements.mode.value=d.values.mode;
    form.elements.mode.dispatchEvent(new Event('change'));
  }
  for (const [name,value] of Object.entries(d.values)) {
    const control=form.elements.namedItem(name);
    if (control) control.value=value;
  }
  if ($('#duplex')) {
    $('#offset').value=d.offset;
    $('#duplex').value=d.duplex;
    $('#duplex').dispatchEvent(new Event('change'));
  }
  form.querySelectorAll('.coords input').forEach((el,i)=>el.value=d.coords[i]);
  for (const el of form.querySelectorAll('#members input')) el.checked=d.members.includes(el.value);
  if (form.elements.namedItem('kind')) form.elements.kind.dispatchEvent(new Event('change'));
  if (form.elements.namedItem('signal')) form.elements.signal.dispatchEvent(new Event('change'));
  $('#members')?.dispatchEvent(new Event('change'));
  $('#error').textContent=d.error;
  pending=true;
  $('#undo').disabled=false;
}
function initEditing() {
  $('#revert').onclick=()=>travel(past,future);
  $('#redo').onclick=()=>travel(future,past);
  $('#draftJump').onclick=()=>{
    canLeave();
    const d=draftsByItem.values().next().value;
    if (!d) return render();
    page=d.page;
    key=d.key;
    activeZone='';
    $('#search').value=$('#filter').value=$('#find').value=$('#kindFilter').value='';
    render();
    $('#editor').scrollIntoView({block:'nearest'});
  };
  document.addEventListener('keydown',e=>{
    if (busy || $('dialog[open]') || !(e.metaKey||e.ctrlKey) || e.altKey ||
        e.target.matches('input,textarea,select,[contenteditable]')) return;
    const k=e.key.toLowerCase();
    if (k==='z' || k==='y') {
      e.preventDefault();
      $(k==='y'||e.shiftKey?'#redo':'#revert').click();
    }
  });
}

function reviewChanges() {
  const summary=$('#summary'), list=$('#diff'), lines=[];
  summary.replaceChildren();
  list.replaceChildren();
  function append(parent,tag,text) {
    const el=document.createElement(tag);
    el.textContent=text;
    parent.append(el);
    return el;
  }
  function warning(text) { append(summary,'p',text); lines.push(text); }
  if (project.origins.size) warning(t('区域和开机记忆仍引用原编号，请核对。','Zones and boot memory still reference the original slots.'));
  if (project.edits.has('packet')) warning(t('通信参数由相应模式的信道共享。','Packet parameters apply to all linked channels.'));
  const counts=[0,0,0], groups=new Map();
  const names={C:t('数字联系人','Contacts'),Z:t('区域','Zones'),G:t('接收组','RX groups'),
    channel:t('信道','Channels'),settings:t('设备设置','Settings'),packet:'MDC / APRS'};
  for (const [k,v] of project.edits) {
    const old=isDirectory(k)?entry(project.base,k):fields(project.base,k);
    const type=typeof k==='number'?'channel':isDirectory(k)?k[0]:k;
    const change=v.deleted?2:old?1:0;
    const action=[t('新增','Add'),t('修改','Edit'),t('删除','Delete')][change];
    counts[change]++;
    if (!groups.has(type)) {
      const section=append(list,'details','');
      section.open=true;
      groups.set(type,{section,title:append(section,'summary',''),count:0});
    }
    const group=groups.get(type);
    group.title.textContent=names[type]+' · '+(++group.count);
    const label=type==='channel'?t('信道 ','Ch ')+k:isDirectory(k)?k:names[type];
    const title=action+' '+label+((v.name||old?.name)?' · '+(v.name||old.name):'');
    const item=append(group.section,'details','');
    item.open=project.edits.size<=8;
    append(item,'summary',title);
    lines.push(title);
    if (project.origins.get(k)) {
      const origin=t('原信道编号 ','Original slot ')+project.origins.get(k);
      append(item,'p',origin);
      lines.push(origin);
    }
    const after=v.deleted?{}:v;
    for (const f of new Set([...Object.keys(old||{}),...Object.keys(after)])) {
      if (old?.[f]===after[f]) continue;
      const fmt=y=>options[f]?.[y]??(y||'—');
      const name=f==='name' && isDirectory(k)?t('名称','Name'):f==='members' && type==='Z'?t('信道成员','Channels'):
        f==='mode'?t('制式','Mode'):labels[f]||f;
      const before=fmt(old?.[f]),now=fmt(after[f]);
      const row=append(item,'div','');
      append(row,'span',name);
      append(row,'del',before);
      append(row,'span','→');
      append(row,'strong',now);
      lines.push('  '+name+'  '+before+' → '+now);
    }
  }
  append(summary,'strong',t('新增 '+counts[0]+'　修改 '+counts[1]+'　删除 '+counts[2],
    'Added '+counts[0]+' · Edited '+counts[1]+' · Deleted '+counts[2]));
  $('#review pre').textContent=lines.join('\n');
  $('#review').showModal();
}

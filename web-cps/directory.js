'use strict';
// The last 2992 bytes of the contact area, RX group slot 256, and the last 1072 bytes of the zone area are reserved.
const FULL_SIZE=70*SECTOR, ZONE_SIZE=102*SECTOR, ZONE_RECORD=520, limits={C:10000,G:255,Z:250};
const hasDirectory=data=>data.length>=FULL_SIZE;
const hasZones=data=>data.length===ZONE_SIZE;
const isDirectory=k=>typeof k==='string' && /^[CGZ][1-9]\d{0,4}$/.test(k);
const kinds=['单呼','组呼','全呼'];
function entryBytes(data,key) {
  check(isDirectory(key),t('无效条目编号','Invalid entry key'));
  if (key[0]==='Z') {
    check(hasZones(data),t('需要支持区域管理的固件和完整项目','Requires Web CPS v3 firmware and a full project'));
    const i=integer(key.slice(1),1,limits.Z)-1;
    const start=70*SECTOR+ZONE_RECORD*i;
    return data.subarray(start,start+ZONE_RECORD);
  }
  check(hasDirectory(data),t('需要支持通讯录的固件和完整项目','Requires Web CPS v2+ firmware and a full project'));
  const contact=key[0]==='C', size=contact?21:80;
  const i=integer(key.slice(1),1,limits[key[0]])-1;
  const start=(contact?13:65)*SECTOR+size*i;
  return data.subarray(start,start+size);
}
function entry(data,key) {
  const r=entryBytes(data,key);
  if (key[0]==='Z') {
    if (blank(r.subarray(4))) return null;
    const d=view(r), bytes=r.subarray(4,20);
    const end=bytes.findIndex(x=>!x || x===255);
    const name=decoder.decode(end<0?bytes:bytes.subarray(0,end));
    const ids=[];
    for (let j=20;j<ZONE_RECORD;j+=2) {
      const id=d.getUint16(j,true);
      if (id===65535) continue;
      if (id>=CAPACITY) return {locked:true,name};
      ids.push(id+1);
    }
    return {name,members:ids.join(',')};
  }
  if (blank(r)) return null;
  const contact=key[0]==='C', d=view(r), bytes=r.subarray(contact?5:0,contact?21:16);
  const end=bytes.findIndex(x=>!x || x===255);
  const name=decoder.decode(end<0?bytes:bytes.subarray(0,end));
  if (contact) {
    const raw=d.getUint32(1,true), number=raw.toString(16);
    if (r[0]>2 || (r[0]===2 ? raw!==0xaaaaaaaa :
      !/^\d+$/.test(number) || +number<1 || +number>16776415)) return {locked:true,name};
    return {name,kind:String(r[0]),number:r[0]===2?'16777215':number};
  }
  const ids=[];
  for (let j=16;j<80;j+=2) {
    const id=d.getUint16(j,true);
    if (id===65535) continue;
    if (id>=limits.C) return {locked:true,name};
    ids.push(id+1);
  }
  return {name,members:ids.join(',')};
}
function putEntry(data,key,p,r=entryBytes(data,key)) {
  const d=view(r), old=entry(data,key);
  check(!old?.locked,t('未知格式受保护','Unknown format is protected'));
  if (key[0]==='Z') {
    if (p.deleted===true) { r.fill(255); r.fill(0,0,4); return; }
    check(typeof p.name==='string' && p.name.trim(),t('请输入名称','Please enter a name'));
    if (old?.name!==p.name) {
      const bytes=encodeName(p.name);
      r.fill(255,4,20);
      r.set(bytes,4);
    }
    if (p.members!==old?.members) {
      check(p.members,t('请至少选择一个信道','Select at least one channel'));
      const ids=p.members.split(',').map(x=>integer(x,1,CAPACITY));
      check(ids.length<=250 && new Set(ids).size===ids.length,t('区域最多 250 个不同信道','A zone can contain at most 250 unique channels'));
      r.fill(255,20);
      ids.forEach((id,i)=>d.setUint16(20+2*i,id-1,true));
      const idSet=new Set(ids), first=ids[0]-1;
      for (let side=0;side<2;side++) {
        const cur=d.getUint16(side*2,true);
        if (!old || !idSet.has(cur+1)) d.setUint16(side*2,first,true);
      }
    }
    return;
  }
  if (p.deleted===true) { r.fill(255); return; }
  check(typeof p.name==='string' && p.name.trim(),t('请输入名称','Please enter a name'));
  const contact=key[0]==='C';
  if (old?.name!==p.name) {
    const bytes=encodeName(p.name);
    r.fill(255,contact?5:0,contact?21:16);
    r.set(bytes,contact?5:0);
  }
  if (contact) {
    r[0]=integer(p.kind,0,2);
    const id=r[0]===2?0xaaaaaaaa:parseInt(String(integer(p.number,1,16776415)),16);
    d.setUint32(1,id,true);
  } else if (p.members!==old?.members) {
    check(p.members,t('请至少选择一个组呼','Select at least one group call'));
    const ids=p.members.split(',').map(x=>integer(x,1,limits.C));
    check(ids.length<=32 && new Set(ids).size===ids.length,t('接收组最多 32 个不同组呼','An RX group can contain at most 32 unique group calls'));
    r.fill(255,16);
    ids.forEach((id,i)=>d.setUint16(16+2*i,id-1,true));
  }
}
function directoryList(data,type) {
  const items=[];
  for (let i=1;i<=limits[type];i++) {
    const c=entry(data,type+i);
    if (c) items.push({...c,i});
  }
  return items;
}
function entryLabel(c) {
  return '#'+c.i+'  '+(c.name||t('未命名','Unnamed'))+(c.locked?t(' · 锁定',' · Locked'):c.kind!==undefined?' · '+kinds[c.kind]+' '+c.number:'');
}
function directoryReferences(data,key) {
  const refs=[], id=+key.slice(1);
  if (key[0]==='Z') return refs;
  const contact=key[0]==='C';
  for (let i=1;i<=CAPACITY;i++) {
    const r=record(data,i);
    if (!(r[0]>>6) && (contact?view(r).getUint16(17,true)+1:r[19])===id) refs.push(t('信道 '+i,'Ch '+i));
  }
  if (contact) for (let i=1;i<=limits.G;i++) {
    const d=view(entryBytes(data,'G'+i));
    for (let j=16;j<80;j+=2) {
      if (d.getUint16(j,true)+1===id) { refs.push(t('接收组 '+i,'RX Group '+i)); break; }
    }
  }
  return refs;
}
function validateDirectory(project) {
  const {data,edits}=project;
  if (!hasDirectory(data)) return;
  const changed=k=>edits.has(k);
  const valid=k=>{ const v=entry(data,k); return v && !v.locked; };
  for (let i=1;i<=CAPACITY;i++) {
    const r=record(data,i);
    if (r[0]>>6) continue;
    const c='C'+(view(r).getUint16(17,true)+1), g='G'+r[19];
    if (changed(i)||changed(c)) check(valid(c),t('信道 '+i+' 缺少有效的发射联系人 '+c,'Channel '+i+' is missing valid TX contact '+c));
    if (r[19] && (changed(i)||changed(g))) check(valid(g),t('信道 '+i+' 缺少有效的接收组 '+g,'Channel '+i+' is missing valid RX group '+g));
  }
  for (let i=1;i<=limits.G;i++) {
    const key='G'+i, group=entry(data,key);
    if (!group || group.locked) continue;
    for (const id of group.members.split(',').filter(Boolean)) {
      if (changed(key)||changed('C'+id))
        check(entry(data,'C'+id)?.kind==='1',t('接收组 '+i+' 需要有效组呼联系人 #'+id,'RX group '+i+' requires valid group-call contact #'+id));
    }
  }
  if (hasZones(data)) {
    for (let i=1;i<=limits.Z;i++) {
      const key='Z'+i, zone=entry(data,key);
      if (!zone || zone.locked || !changed(key)) continue;
      for (const id of zone.members.split(',').filter(Boolean)) {
        check(!blank(record(data,+id)),t('区域 '+i+' 包含空信道 #'+id,'Zone '+i+' references empty channel #'+id));
      }
    }
  }
}

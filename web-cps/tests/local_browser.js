'use strict';
async function localBrowserTest() {
  const select=$('#adapter');
  while ($('#refreshPorts').disabled) await delay(10);
  check(!select.hidden && select.options.length===3 && $('#read').disabled,'require selection');
  select.selectedIndex=2;
  select.dispatchEvent(new Event('change'));
  await $('#refreshPorts').onclick();
  check(select.value==='/dev/cu.test-B' && !$('#read').disabled,'retain selection on refresh');
  await $('#read').onclick();
  check(radio?.ready && !radio.writable && !project.demo && select.hidden,'local read');
  check(project.data.length===ZONE_SIZE && radio.version===3,'zone directory read');
  $('#defaults').click();
  check($('#defaultWarning').hidden && $('#defaultProceed').disabled && $('#defaultStatus').textContent.includes('只读'),'read-only default guard');
  let blocked=false;
  try { await radio.programDefaults(()=>{}); } catch { blocked=true; }
  check(blocked,'read-only transport rejects defaults');
  $('#defaultCancel').click();
  await $('#close').onclick();
  check(!radio && !select.hidden,'allow reselection');
  $('[data-page=maintenance]').click();
  check($('#maintPort').value===select.value && $('#hfBackup').disabled,'HF read-only port selection');
  const hf=HF.local(select.value);
  let denied=false;
  try { await hf.open(); } catch(e) { denied=e.message.includes('HF operations require write access'); }
  check(denied,'read-only local bridge must reject HF writes');
  check(!$('#hfVersions').disabled,'version query allowed with read-only bridge');
  const versions=await hf.versions();
  check(versions.firmware==='v0.4.0' && versions.hf==='2.0.0.0' && !versions.cached,'local versions');
  // Simulate only the HTTP transport. Check the browser emits LE16 across 255.
  const actions=[], plan=HF.plan('upgrade',0x0294a822,new Map());
  hf.post=async(action,body)=>{
    if(action==='hf-sector') {
      check(body.length===2 && (body[0]|(body[1]<<8))===actions.length-1,'HF sector index');
    }
    actions.push(action);
    return new Uint8Array(4);
  };
  await hf.program(plan,new Uint8Array(HF.size),()=>{});
  check(actions[0]==='hf-update-full' && actions.length===375 && actions[374]==='hf-verify','full HF update');
}
localBrowserTest().then(()=>document.body.textContent='PASS Web CPS · local serial selector and 408 blocks')
  .catch(e=>document.body.textContent='FAIL '+e.stack+' '+$('#notice').textContent);

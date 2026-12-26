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
  await $('#close').onclick();
  check(!radio && !select.hidden,'allow reselection');
}
localBrowserTest().then(()=>document.body.textContent='PASS Web CPS · local serial selector and 408 blocks')
  .catch(e=>document.body.textContent='FAIL '+e.stack+' '+$('#notice').textContent);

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
  check(project.data.length===FULL_SIZE && radio.version===2,'directory read');
  await $('#close').onclick();
  check(!radio && !select.hidden,'allow reselection');
}
localBrowserTest().then(()=>document.body.textContent='PASS Web CPS · local serial selector and 280 blocks')
  .catch(e=>document.body.textContent='FAIL '+e.stack+' '+$('#notice').textContent);

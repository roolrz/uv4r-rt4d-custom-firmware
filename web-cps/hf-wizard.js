'use strict';

let hfArchive=null;
function saveHFArchive() {
  downloadBlob(hfArchive.bytes,'HF6853-'+hfArchive.manifest.version+'-backup.zip','application/zip');
}

function mountHF(blocked) {
  const versions=document.createElement('div');
  versions.className='maint-card';
  versions.innerHTML='<div class="actions"><button id="hfVersions">'+t('读取当前固件版本','Read current firmware versions')+'</button>'+
    '<small>'+t('主控 + HF6853 基带 · 正常开机 → 设置 → 串口调试','Controller + HF6853 · Normal startup → Settings → Serial console')+'</small></div>';
  $('#maintProgress').before(versions);
  $('#hfVersions').disabled=blocked;
  $('#hfVersions').onclick=()=>runMaintTask(()=>hfWizard('versions'));
  const card=document.createElement('div');
  card.className='maint-card hf-card';
  card.innerHTML='<h3>HF6853 · '+t('数字基带','Digital baseband')+'</h3>'+
    '<div>'+t('使用原厂 FM100B 1.2.0.32 BIN 在本机合成所选基带。升级将重写全部 373 个基带应用扇区。电台正常开机，进入串口调试。','Supply the factory FM100B 1.2.0.32 BIN to assemble the selected baseband locally. Updates rewrite all 373 application sectors. Start normally and open Serial console.')+'</div>'+
    '<label>'+t('升级目标','Upgrade target')+'<select id="hfVariant"></select></label>'+
    '<div>'+t('多模式版含 DMR 和实验性 YSF DN、NXDN、P25、D-STAR、M17、APRS。请先更新主控。','Update the controller first. The combined build includes DMR and experimental YSF DN, NXDN, P25, D-STAR, M17 and APRS.')+'</div>'+
    '<div class="actions"><button id="hfBackup">'+t('备份基带','Back up baseband')+'</button>'+
    '<button id="hfResume">'+t('继续备份','Resume backup')+'</button>'+
    '<button class="primary" id="hfUpgrade">'+t('差分升级至 ','Update to ')+HF.name(HF.latest)+'</button>'+
    '<button id="hfRestore">'+t('恢复备份前版本','Restore pre-backup version')+'</button>'+
    '<button id="hfDownload">'+t('重新下载基带备份','Download backup again')+'</button></div>'+
    '<small>'+t('实验功能。备份会临时改写基带两个扇区，读完须再次长按确认恢复。只支持已识别的基带镜像。','Experimental. Backup temporarily rewrites two baseband sectors. Confirm again on the radio to restore them. Only recognized baseband images are supported.')+'</small>';
  const variant=card.querySelector('#hfVariant');
  const names={multi:t('多模式','Multimode'),reduced:t('旧版 DMR + YSF DN','Legacy DMR + YSF DN')};
  for(const id of HF.upgrades) {
    const title=HF.name(id)+' · '+names[id];
    variant.add(new Option(title,id));
  }
  variant.onchange=()=>{card.querySelector('#hfUpgrade').textContent=t('差分升级至 ','Update to ')+HF.name(variant.value);};
  if(localPort && $('#adapter').dataset.readonly==='true') {
    blocked=true;
    card.querySelector('small').textContent=t('本机代理为只读模式。基带备份需临时写入读取程序，已禁用。','Read-only local bridge. HF backup requires a temporary reader write and is disabled.');
  }
  $('#maintProgress').before(card);
  for(const mode of ['Backup','Resume','Upgrade','Restore']) {
    const button=$('#hf'+mode);
    button.disabled=blocked;
    button.onclick=()=>{
      const selected=variant.value;
      runMaintTask(()=>hfWizard(mode.toLowerCase(),selected));
    };
  }
  $('#hfDownload').hidden=!hfArchive;
  $('#hfDownload').onclick=saveHFArchive;
}

async function hfWizard(initial, upgrade=HF.latest) {
  const titles={versions:t('读取当前固件版本','Read current firmware versions'),resume:t('继续备份','Resume backup'),backup:t('备份基带','Back up baseband'),upgrade:t('差分升级至 ','Update to ')+HF.name(upgrade),
    restore:t('恢复备份前版本','Restore pre-backup version')};
  const risk={
    resume:t('仅用于已安装临时读取程序的电台。直接从头读取两遍，不重新安装。完成后需长按确认写回原来的两个扇区。',
      'For radios with the temporary reader already installed. Start two new passes without reinstalling. Confirm on the radio afterwards to restore both original sectors.'),
    backup:t('将临时写入 0x011000 和 0x185000 两个扇区。读两遍约需 7 分钟（2 MiB），之后必须恢复。重构版基带的读取程序仅经过离线验证。',
      'Temporarily writes sectors 0x011000 and 0x185000. Two reads take about 7 minutes for 2 MiB. Restore afterwards. Readers for reconstructed basebands have only been tested offline.'),
    upgrade:(upgrade===HF.latest?t('请先刷 v1.0.0 主控。扩展区 0x187000–0x18EFFF 只写空白页（最多 8 页）。首次写入后须再次长按确认。','Install controller v1.0.0 first. Only blank pages at 0x187000–0x18EFFF are programmed (up to 8). Confirm again after staging. '):'')+t('全刷基带应用区 0x011000–0x185FFF（373 个扇区），同版本也会重刷。声码器会擦除并写回原内容。升级会移除临时读取程序。中断可能需要专用工具恢复。',
      'Rewrites all 373 application sectors at 0x011000–0x185FFF even on reinstall. Erases and rewrites the unchanged vocoder and removes the temporary reader. Recovery after interruption may require separate tools.'),
    restore:t('只用于移除临时读取程序，按设备 CRC 恢复原版本的一个或两个扇区。无法修复任意中断的升级。',
      'Removes the temporary reader only. Device CRC selects one or two original sectors. This cannot repair arbitrary interrupted upgrades.')
  };
  const dlg=document.createElement('dialog');
  dlg.id='hfWizard';
  dlg.setAttribute('aria-labelledby','hfTitle');
  dlg.innerHTML='<small>'+(initial==='versions'?'DM-UV4R':'HF6853')+' · '+titles[initial]+'</small><h3 id="hfTitle"></h3>'+
    '<div id="hfText"></div><div id="hfSelect">'+
    '<label>'+t('从原厂升级包解压并选择','Extract and select from the factory package')+
    ' <code>FM100B_V1.2.0.32_20260130.bin</code><input id="hfFile" type="file" accept=".bin"></label>'+
    '<small>'+t('预期 SHA-256','Expected SHA-256')+'<br><code>'+HF.digest('stock')+'</code></small>'+
    '<label class="ack-check"><input id="hfAck" type="checkbox">'+t('我了解擦写风险，会保持供电、连接和页面开启。','I accept the flash risks and will keep power, cable and page connected.')+'</label></div>'+
    '<div role="status" id="hfStatus"></div><progress hidden></progress>'+
    '<div class="actions"><button id="hfSave" hidden>'+t('下载 ZIP','Save ZIP')+'</button>'+
    '<button id="hfCancel"></button><button id="hfNext" class="primary"></button></div>';
  document.body.append(dlg);
  const next=$('#hfNext'), cancel=$('#hfCancel'), message=$('#hfStatus'), bar=dlg.querySelector('progress');
  const select=$('#hfSelect'), file=$('#hfFile'), ack=$('#hfAck'), save=$('#hfSave');
  const closeText=t('关闭','Close'), nextText=t('下一步','Next');
  let link,images,partial,installed,writing=false,archive=false,readError='',showResult=false;
  function step(title,body='',info='') {
    $('#hfTitle').textContent=title;
    $('#hfText').textContent=body;
    message.textContent=info;
    message.className='';
    bar.hidden=next.hidden=cancel.hidden=select.hidden=true;
    next.disabled=true;
    cancel.onclick=next.onclick=null;
  }
  function progress(text,n,max) {
    message.textContent=text;
    bar.hidden=false;
    bar.max=max;
    bar.value=n;
  }
  function pause(label,timeout=0) {
    return new Promise(resolve=>{
      let timer;
      function end(ok) {
        clearTimeout(timer);
        next.hidden=cancel.hidden=true;
        next.onclick=cancel.onclick=null;
        resolve(ok);
      }
      cancel.textContent=label?t('取消','Cancel'):closeText;
      cancel.hidden=false;
      cancel.onclick=()=>end(false);
      if(label) {
        next.hidden=next.disabled=false;
        next.textContent=label;
        next.onclick=()=>end(true);
      }
      if(timeout) timer=setTimeout(()=>end(false),timeout);
    });
  }
  async function pick() {
    step(t('1 · 校验原厂固件','1 · Verify factory firmware'),risk[initial]);
    select.hidden=false;
    const chosen=pause(nextText);
    next.disabled=true;
    ack.onchange=()=>{next.disabled=!images||!ack.checked;};
    file.onchange=async()=>{
      images=partial=null;
      next.disabled=true;
      const selected=file.files[0];
      if(!selected) return;
      file.disabled=true;
      message.className='';
      message.textContent=t('校验 SHA-256 并合成差分…','Checking SHA-256 and applying patches…');
      try {
        check(selected.size===HF.size,t('长度不符。请选解压后的 1,527,808 字节基带 BIN。','Select the extracted 1,527,808-byte baseband BIN.'));
        const prepared=await HF.prepare(new Uint8Array(await selected.arrayBuffer()));
        partial=HF.recovery(prepared);
        images=prepared;
        message.textContent=t('原厂 BIN 和差分结果均通过 SHA-256 校验。','Factory BIN and patch results passed SHA-256 verification.');
        message.className='maint-ok';
        ack.onchange();
      } catch(e) {
        message.className='maint-alert';
        message.textContent=e.message;
      } finally { file.disabled=false; }
    };
    return chosen;
  }
  async function startConsole(operation) {
    const timer=setTimeout(()=>{
      message.textContent=t('正在等待串口空闲。若电台还在透传页，请长按红色返回键 2 秒。已在串口调试页请保持不动。','Waiting for serial idle. Hold red BACK for 2 seconds only if still in the bridge. Stay on Serial console otherwise.');
    },900);
    try { await operation(); } finally { clearTimeout(timer); }
  }
  async function selectLink() {
    if(localPort) return HF.local($('#adapter').value);
    check(navigator.serial,t('请用桌面 Chrome / Edge 或本机代理。','Use desktop Chrome / Edge or the local bridge.'));
    const port=await navigator.serial.requestPort({});
    check(!(isMacOs() && isPl2303Port(port)),pl2303WebSerialHint(port));
    return new HF.WebLink(port);
  }
  async function readVersions() {
    step(t('进入串口调试','Enter Serial console'),
      t('正常开机，进入「设置 → 串口调试」，然后点读取。无需长按菜单键或选择固件文件。',
        'Start normally, open Settings → Serial console and click Read. No MENU hold or firmware file is needed.'),
      localPort?$('#adapter').value:'');
    if(!await pause(t('读取','Read'))) return;
    step(t('正在读取主控和基带版本…','Reading controller and baseband versions…'),
      t('请保持在串口调试页。','Stay on Serial console.'));
    link=await selectLink();
    if(!localPort) await link.open();
    const {firmware,hf,cached}=await link.versions();
    const controller=t('主控固件','Controller firmware')+'   '+(firmware||t('旧版不支持查询','Unsupported on this build'));
    const baseband=t('数字基带 HF6853','HF6853 baseband')+'   '+(hf||t('未收到版本','Unavailable'))+
      (cached && hf?t('（主控缓存）',' (cached)'):'');
    const note=cached?t('旧主控只提供基带缓存。更新主控后可实时查询两个版本。','Older controllers only expose cached HF data. Update the controller for live queries.'):
      !hf?t('基带未应答。若正在运行临时读取程序，请先完成备份和恢复。','No baseband reply. If the temporary reader is installed, finish backup and restore first.'):'';
    step(t('当前固件版本','Current firmware versions'),controller+'\n'+baseband,note);
    message.className=note?'maint-alert':'maint-ok';
    showResult=true;
  }
  async function connect(mode,stagedCRC=null) {
    step(t('2 · 进入串口调试','2 · Enter Serial console'),
      stagedCRC!==null?t('扩展区已写入并核验，应用区尚未更新。保持在串口调试页，点击下一步，再次长按菜单键确认应用区升级。','Extension verified. Application still unchanged. Stay on Serial console, click Next and hold MENU again to authorize the application update.'):
      mode==='resume'?t('请确认电台已回到「设置 → 串口调试」。若还在透传页，长按红色返回键 2 秒退出。松开按键，点下一步直接开始读取。','Return to Settings → Serial console. If the bridge is active, hold red BACK for 2 seconds to exit. Release all keys and click Next to start reading.'):
      t('正常开机，不按 PTT。按四点菜单键 → 设置 → 串口调试，停留在调试页。先松开所有按键，再点下一步发送升级请求。',
        'Start normally without PTT. Press four-dot MENU → Settings → Serial console. Stay there. Release all keys, then click Next to request the bridge.'),
      installed?t('读取程序仍在基带上。请继续恢复。','Reader still installed. Proceed with restore.'):localPort?$('#adapter').value:t('下一步请选择电台编程线的串口。','Choose the radio programming cable when prompted.'));
    if(!await pause(nextText)) return false;
    if(!link) link=await selectLink();
    step(t('正在请求基带透传…','Requesting baseband bridge…'));
    await link.open();
    if(mode==='resume') return true;
    await startConsole(()=>link.request());
    step(t('3 · 在电台上确认','3 · Confirm on the radio'),
      t('20 秒内单独长按四点菜单键 2 秒，看到「等待电脑连接」后松开。按返回键取消。',
        'Within 20 seconds hold four-dot MENU alone for 2 seconds. Release when the radio waits for the PC. BACK cancels.'),
      t('等待机身确认…','Waiting for panel confirmation…'));
    next.hidden=false;
    next.textContent=nextText;
    await link.grant();
    const deadline=performance.now()+25000;
    message.textContent=t('已确认。请在 25 秒内继续。下一步会握手、核对应用区 CRC 并执行操作。','Confirmed. Continue within 25 seconds to handshake, check the application CRC and proceed.');
    check(await pause(nextText+' · '+titles[mode],25000) && performance.now()<deadline,
      t('已取消或超时，等待电台自动回到调试页。','Cancelled or expired. Wait for the radio to return to the console.'));
    step(t('4 · 握手并核对应用区 CRC','4 · Handshake and check application CRC'));
    const crc=await link.identify();
    if(installed) check(HF.known(crc)===installed,t('设备与刚安装的读取程序不匹配。','Device does not match the installed reader.'));
    const plan=HF.plan(mode,crc,partial,upgrade);
    if(plan.upgrade && plan.target===HF.latest) {
      check(stagedCRC===null || stagedCRC===crc,t('设备应用已变化','Application changed between sessions'));
      step(t('核对基带扩展区','Check baseband extension'),t('只写空白扇区，保持供电和连接。','Only blank sectors will be written. Keep the radio connected and powered.'));
      const staged=await link.stageBank(images.bank,crc,(i,a)=>{
        writing=true;
        progress(t('写入扩展区','Writing extension')+' · '+hexWord(a),i,8);
      });
      if(staged) {
        writing=false;
        step(t('扩展已核验，等待退出透传','Extension verified. Waiting for bridge close'));
        await link.finish();
        await link.close();
        return connect(mode,crc);
      }
    }
    const image=images[plan.target];
    HF.verify(plan.target,image);
    const result=HF.name(plan.target)+' · CRC '+hexWord(HF.deviceCRC(image));
    step(titles[mode],t('请勿断电、拔线或切换页面。','Keep the radio powered and connected. Stay on this page.')+'\n'+hexWord(crc)+' → '+result);
    writing=true;
    const actual=await link.program(plan,image,(i,a)=>progress((i+1)+' / '+plan.addresses.length+' · '+hexWord(a),i,plan.addresses.length));
    check(actual===HF.deviceCRC(image),t('写后 CRC 不匹配','Final CRC mismatch'));
    writing=false;
    if(mode==='backup') installed=plan.target;
    if(mode==='restore') installed=null;
    step(t('CRC 已确认，等待主控退出透传…','CRC verified. Waiting for the MCU to close the bridge…'),result);
    const prompt=setTimeout(()=>{
      message.textContent=t('若电台仍显示透传，请长按红色返回键 2 秒。等待调试页重新出现。','If still in the bridge, hold red BACK for 2 seconds. Wait for the console to return.');
    },6000);
    try { await link.finish(); } finally { clearTimeout(prompt); }
    return result;
  }
  async function capture() {
    step(t('5 · 正在读取基带 NOR','5 · Reading baseband NOR'),
      t('保持连接，两轮数据必须逐字节相同。停止读取后仍须恢复。','Stay connected. Both passes must match byte for byte. Restore even if stopped.'));
    if(initial==='resume') await startConsole(()=>link.rx(true));
    else await link.rx();
    let stop=false;
    cancel.hidden=false;
    cancel.textContent=t('停止读取并恢复','Stop reading and restore');
    cancel.onclick=()=>{stop=true;cancel.hidden=true;};
    try {
      hfArchive=await HF.capture(link,images,installed,(pass,n,size)=>
        progress(t('第 ','Pass ')+pass+'/2 · '+Math.floor(100*n/size)+'%',(pass-1)*size+n,2*size),()=>stop);
      installed=hfArchive.reader;
      archive=true;
      save.hidden=false;
      save.onclick=saveHFArchive;
    } catch(e) { readError=e.message; }
    step(t('6 · 长按返回键退出读取','6 · Hold BACK to exit the reader'),
      t('现在长按电台红色返回键 2 秒，保持连接。回到调试页后再次申请透传，恢复原版本。','Hold the red BACK key for 2 seconds now. Stay connected. Request the bridge again to restore the original version.'),
      readError||t('两次读取一致。ZIP 包含实读和替换两个扇区后的推导镜像，请私下保存。','Both reads match. Keep the ZIP with captured and reconstructed images private.'));
    if(archive) {
      try { saveHFArchive(); } catch { message.textContent=t('请手动下载 ZIP，然后继续恢复。','Save the ZIP manually and continue restoring.'); }
    }
    await HF.waitForBack(link);
    await link.close();
  }
  dlg.oncancel=e=>{e.preventDefault();if(!cancel.hidden && bar.hidden && !installed) cancel.click();};
  dlg.showModal();
  try {
    if(initial==='versions') { await readVersions(); return; }
    if(!await pick()) return;
    check(images && ack.checked,t('文件校验或确认未完成','Verification or consent missing'));
    let result=await connect(initial);
    if(!result) return;
    if(initial==='backup'||initial==='resume') {
      await capture();
      result=await connect('restore');
      check(result,t('恢复已取消。','Restore cancelled.'));
    }
    showResult=true;
    step(initial==='upgrade'?t('基带写入完成，CRC 已通过','Baseband written and CRC verified'):t('已恢复备份前版本','Pre-backup version restored'),
      result+'\n'+t('请正常重启电台。','Restart the radio normally.'),
      readError|| (archive?t('备份已生成，请确认 ZIP 下载成功。','Backup ready. Check the ZIP download.'):''));
    message.className=readError?'maint-alert':'maint-ok';
  } catch(e) {
    showResult=true;
    const hint=writing && initial==='upgrade'?t('写入未确认，请保留供电并检查设备状态。不要使用备份恢复向导修复升级。','Write not verified. Keep power connected and check the device. Backup restore cannot repair an upgrade.'):
      installed||writing||initial==='resume'?t('请回到串口调试页。读取程序已安装时，可用「继续备份」重新读取，或用「恢复备份前版本」移除读取程序。','Return to Serial console. If the reader is installed, choose Resume backup or Restore pre-backup version.') : '';
    step(t('操作未完成','Operation incomplete'),hint,e.name==='NotFoundError'?t('未选择串口','No port selected'):e.message);
    message.className='maint-alert';
  } finally {
    if(link && !(localPort && initial==='versions')) await link.close().catch(()=>{});
    if(showResult) await pause(null);
    dlg.close();
    dlg.remove();
  }
}

'use strict';
// Lightweight zero-dependency Chinese / English i18n for DM-UV4R Web CPS.
const I18N_STORAGE_KEY = 'dmuv4r-cps-lang';
let LANG = (() => {
  try {
    const q = new URLSearchParams(location.search).get('lang');
    if (q === 'en' || q === 'zh') return q;
    const saved = localStorage.getItem(I18N_STORAGE_KEY);
    if (saved === 'en' || saved === 'zh') return saved;
  } catch {}
  return 'zh';
})();

const t = (zh, en) => LANG === 'en' ? en : zh;

const STATIC_TEXT = {
  'batch.edit':['批量编辑','Batch edit'], 'batch.in':['导入 CSV','Import CSV'], 'batch.out':['导出 CSV','Export CSV'],
  'batch.replace':['按原编号导入，允许覆盖已有信道','Use file slots and overwrite existing channels'],
  'batch.help':['默认追加到空槽并设为只收。覆盖模式保留文件中的收发权限。DMR 联系人和接收组按本项目编号引用。','Append as RX only by default. Overwrite uses file TX permissions. DMR references use this project’s contact and group numbers.'],
  'review.text':['文本明细','Text details'],
  'history.undo':['撤销','Undo'], 'history.redo':['重做','Redo'],
  'tg.title': ['新建通话组', 'New Talkgroup'],
  'tg.name': ['名称', 'Name'],
  'tg.add': ['添加到项目并选用', 'Add to Project & Select'],
  'nav.memory': ['存储信道', 'Memories'],
  'nav.digital': ['数字通信', 'Digital'],
  'nav.data': ['数据通信', 'Data'],
  'nav.device': ['电台', 'Radio'],
  'btn.duplicate': ['复制为新信道', 'Duplicate'],
  'nav.channels': ['全部信道', 'All Channels'],
  'nav.zones': ['区域管理', 'Zones'],
  'nav.settings': ['设备设置', 'Settings'],
  'nav.mdc': ['MDC1200', 'MDC1200'],
  'nav.packet': ['APRS', 'APRS'],
  'nav.contacts': ['数字联系人', 'Contacts'],
  'nav.groups': ['接收组', 'RX Groups'],
  'nav.maintenance': ['固件与备份', 'Firmware & Backup'],
  'btn.close': ['断开', 'Disconnect'],
  'btn.refreshPorts': ['刷新串口', 'Refresh Ports'],
  'btn.write': ['写入电台', 'Write to Radio'],
  'btn.defaults': ['默认写频配置', 'Default Codeplug'],
  'btn.load': ['打开项目', 'Open Project'],
  'btn.download': ['导出项目', 'Export Project'],
  'btn.add': ['＋ 新建', '+ New'],
  'btn.up': ['↑ 交换编号', '↑ Swap'],
  'btn.down': ['↓ 交换编号', '↓ Swap'],
  'btn.remove': ['删除', 'Delete'],
  'btn.revert': ['撤销操作', 'Undo'],
  'btn.deleteEntry': ['删除', 'Delete'],
  'btn.undo': ['还原', 'Revert'],
  'btn.save': ['应用到项目', 'Apply'],
  'btn.cancel': ['取消', 'Cancel'],
  'btn.confirm': ['确认写入', 'Confirm Write'],
  'btn.flashCancel': ['取消', 'Cancel'],
  'btn.flashConfirm': ['确认刷写', 'Confirm Flash'],
  'list.title': ['信道', 'Channels'],
  'list.allModes': ['全部模式', 'All Modes'],
  'list.organizeNote': ['交换后区域仍引用原编号', 'Zones keep the original slot numbers'],
  'list.empty': ['没有符合条件的信道', 'No matching channels'],
  'th.slot': ['编号', 'Slot'],
  'th.name': ['信道名', 'Name'],
  'th.mode': ['模式', 'Mode'],
  'th.rx': ['接收 MHz', 'RX MHz'],
  'th.tx': ['发射 MHz', 'TX MHz'],
  'th.power': ['功率', 'Power'],
  'dir.allKinds': ['全部类型', 'All Types'],
  'dir.groupCall': ['组呼', 'Group Call'],
  'dir.privateCall': ['单呼', 'Private Call'],
  'dir.allCall': ['全呼', 'All Call'],
  'dlg.writeTitle': ['确认写入电台', 'Confirm Write to Radio'],
  'dlg.writeNote': ['请保持供电和串口连接，写入期间不要操作电台。建议先导出项目备份。', 'Keep power and serial cable connected; do not operate the radio while writing. Exporting a project backup first is recommended.'],
  'dlg.flashTitle': ['确认刷写固件', 'Confirm Firmware Flash'],
  'dlg.flashNote': ['请保持供电和串口连接，擦写期间切勿断电或拔线。', 'Keep power and serial cable connected; never power off or unplug during erase/write.']
};

const STATIC_ATTR = {
  search: ['placeholder', '搜索编号、名称、频率', 'Search slot, name, frequency'],
  searchAria: ['aria-label', '搜索信道', 'Search channels'],
  filterAria: ['aria-label', '筛选模式', 'Filter mode'],
  adapterAria: ['aria-label', '选择串口', 'Select serial port'],
  find: ['placeholder', '搜索名称、ID 或编号', 'Search name, ID, or index'],
  findAria: ['aria-label', '查找通讯录', 'Search directory'],
  kindFilterAria: ['aria-label', '呼叫类型', 'Call type']
};

function applyStaticI18n() {
  document.documentElement.lang = LANG === 'en' ? 'en' : 'zh-CN';
  document.title = t('DM-UV4R · Web CPS', 'DM-UV4R · Web CPS');
  for (const el of document.querySelectorAll('[data-i18n]')) {
    const entry = STATIC_TEXT[el.dataset.i18n];
    if (entry) el.textContent = t(entry[0], entry[1]);
  }
  const setAttr = (sel, key) => {
    const el = document.querySelector(sel);
    const entry = STATIC_ATTR[key];
    if (el && entry) el.setAttribute(entry[0], t(entry[1], entry[2]));
  };
  setAttr('#search', 'search');
  setAttr('#search', 'searchAria');
  setAttr('#filter', 'filterAria');
  setAttr('#adapter', 'adapterAria');
  setAttr('#find', 'find');
  setAttr('#find', 'findAria');
  setAttr('#kindFilter', 'kindFilterAria');
  const toggle = document.querySelector('#langToggle');
  if (toggle) toggle.textContent = LANG === 'en' ? '中文' : 'English';
}

function setLang(next) {
  if (next !== 'zh' && next !== 'en') return;
  if (typeof canLeave === 'function' && !canLeave()) return;
  const wasIntro = document.querySelector('#notice')?.textContent === (typeof introText === 'function' ? introText() : '');
  LANG = next;
  try { localStorage.setItem(I18N_STORAGE_KEY, LANG); } catch {}
  if (typeof refreshI18nTables === 'function') refreshI18nTables();
  applyStaticI18n();
  const sel = document.querySelector('#adapter');
  if (sel && sel.options.length && sel.options[0].value === '') {
    sel.options[0].textContent = sel.options.length > 1 ? t('请选择串口', 'Select serial port') : t('未找到串口', 'No serial ports found');
  }
  if (typeof render === 'function') render();
  if (wasIntro && typeof notice === 'function' && typeof introText === 'function') notice(introText());
}

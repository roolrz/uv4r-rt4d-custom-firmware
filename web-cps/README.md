# DM-UV4R Web CPS

本地静态网页，使用原生 HTML、CSS 和 JavaScript，无需安装前端依赖。支持浏览器 [Web Serial](https://developer.chrome.com/docs/capabilities/serial) 和 Python 本机串口代理。项目、原厂文件和备份均在本机处理。

**主控和基带分别升级。** 发行包的 `release-bundle.js` 内置配套的 [AT32 主控应用](../firmware/README_ZH.md)和主控 Dumper。`hf-delta.js` 单独提供 [HF6853 重构基带](../hf685x/README_ZH.md) 及临时读取程序的差分。基带应用源码闭源，需用户自备指定原厂 BIN。详见[存储保护范围](../docs/flash-layout.md#中文)。

The release embeds the [AT32 controller](../firmware/README.md) and controller Dumper. [Reconstructed HF6853 firmware](../hf685x/README.md) is a separate closed-source application delivered as a delta against your factory BIN. Updating the controller leaves the baseband unchanged.

> **从 0.4.0 版本开始，本项目不再保证主控固件与原厂 HF6853 基带固件兼容。**
>
> Starting with controller firmware 0.4.0, we no longer guarantee compatibility with the factory HF6853 baseband firmware.

| 操作 / Operation | 电台入口 / Radio mode | 使用范围 / Scope |
| --- | --- | --- |
| 写频 / Codeplug | 电脑写频 / PC programming | 设置、信道、区域和通讯录 / Settings, channels, zones and DMR directory |
| 读取当前固件版本 / Read current firmware versions | 串口调试 / Serial console | 主控和 HF6853，只读 / Both chips, read-only |
| 主控维护 / Controller maintenance | 按 PTT 开机刷写，正常重启读 Dumper / PTT to flash, normal startup to read | 主控及主控 SPI NOR / Controller and its SPI NOR |
| 基带备份与升级 / Baseband backup and update | 串口调试，按向导确认 / Serial console, follow wizard | HF6853 独立 NOR / Separate baseband NOR |

写频协议 v1/v2/v3 与两颗芯片的软件版本无关。数字联系人和接收组读写需要 v2 及以上，区域管理需要 v3。切换到维护操作前请断开写频连接。

## 本机串口

按上表选择电台模式，关闭占用编程线的程序。macOS 可双击 `web-cps/reconnect.command`。也可以在仓库根目录用 Python 3 启动。

```sh
python3 -B web-cps/local.py
```

在网页右上角选择串口。写频时点「读取本机串口」，查版本或升级时直接进入「固件与备份」。插拔编程线后可点击「刷新串口」。换线前先点「断开」。终端窗口在操作期间须保持打开，结束后按 Control-C 退出。macOS 只列出 `cu.*`，避免同一串口同时显示 tty 和 cu 两个名称。

可加 `--read-only` 强制只读。若需固定到指定设备，使用 `--port 设备路径`，配合 `--connect` 可在打开网页时自动读取。macOS 的 PL2303 故障恢复需要 Apple 命令行开发工具。

本机程序仅监听 127.0.0.1，启动时生成临时地址，请勿分享此地址。串口由 Python 独占使用，连接阶段失败可尝试一次 PL2303 重新枚举。读取与写入沿用网页的地址、校验和确认流程。闲置 15 分钟后本机程序释放串口，若要继续可断开再连接。

## 静态网页直连

在桌面 Chrome 或 Edge 打开 `index.html`。如果浏览器未开放本地文件串口权限，在仓库根目录运行下列命令，然后访问 [本机网页](http://127.0.0.1:8080/)。

```sh
python3 -m http.server 8080 --bind 127.0.0.1 --directory web-cps
```

1. 电台正常开机，在「设置 → 电脑写频」等待连接。只需备份配置时，读取后导出项目即可。关闭其他占用串口的程序。
2. 点「连接并读取」，在浏览器弹出的全部可用串口中选择电台编程线。连接后右上角显示设备型号和权限。读完后建议先导出原始项目。示例项目禁止写入。
3. 切换信道或页面时，有效修改自动保存到当前页面内的本地项目，也可以手动点「应用到项目」。关闭页面前导出 JSON 留待下次打开。项目含设置、信道和可用的数字通讯录原始数据、修改记录，可能包含呼号、位置、短信等隐私。请勿公开。
4. 点击「写入电台」核对差异。写入期间保持供电和连接，回读校验通过后重启。若中途报错，请重新读取核对，多个扇区之间没有断电回滚。
5. 继续离线工作时，打开此前导出的项目再连接电台。只有读取的数据与项目原始数据完全一致时才能直接写入修改。JSON 不提供任意二进制覆盖或整机恢复。

## 默认写频配置 / Default Codeplug

没有可用码表或主设置区损坏时，在电台进入「设置 → 电脑写频」，在 CPS 选择「默认写频配置 → 连接并检查」。已经读取电台的用户可直接打开「默认写频配置」。核对串口、覆盖范围和变更扇区数，按需保存原数据，勾选确认后点「写入默认配置」。保持供电，待回读验证通过后重启。电台仍需能进入写频模式并可靠读写 SPI NOR。

内置配置全部只收，含 VHF 和 UHF 模拟信道、APRS 监听。写频协议 v2 起另含 DMR TG 9、联系人和接收组，v3 增加 Default 区域。写入将替换对应表的全部记录，包括锁定条目，并重置设备设置、功率记录和 APRS / MDC 参数。DMR ID 1 仅为占位值。启用发射前请核对频率、身份和权限。保留禁发频段和表尾保留字节，不改 VFO、备用设置、字库、校准或固件。

「下载默认项目」可离线获取不含本机数据的 JSON。直接恢复使用内置配置。普通 JSON 仍需匹配电台原始数据。主设置标记无效时可下载原始写频区 `.bin` 供排查，文件按 CPS 扇区顺序排列，不能作完整 SPI 备份导入。

To recover missing or damaged settings, open Settings → PC programming on the radio and choose Default Codeplug → Connect & check. Review the port and affected sectors, save the current data if needed, then acknowledge the overwrite and choose Write defaults. Keep the radio powered until verification finishes and restart it. The radio must still support reliable programming reads and writes.

All memories are RX only. The profile includes VHF and UHF FM and APRS reception. Protocol v2 adds DMR TG 9 with a contact and RX group. V3 adds the Default zone. Recovery replaces all records in the listed tables, including locked entries, and resets device settings, power history and APRS / MDC data. Replace placeholder DMR ID 1 and check frequencies and permissions before enabling TX. TX exclusions, reserved table tails, VFO, backup settings, fonts, calibration and firmware are preserved.

Download defaults saves an offline JSON template without device data. Recovery always uses the built-in profile. Ordinary JSON files still require a matching radio baseline. With an invalid settings marker, the raw diagnostic download contains only the codeplug in CPS sector order. It cannot be imported as a full SPI backup.

## 读取当前固件版本 / Read current firmware versions

断开写频连接。电台正常开机，进入「设置 → 串口调试」。在 CPS 的「固件与备份」点击「读取当前固件版本」，一次读取主控和 HF6853 基带版本。无需原厂文件或长按菜单键，只读代理也支持。旧主控可能只能提供基带缓存，页面会注明。新版主控若未收到基带应答，仍会显示主控版本。

Disconnect the programming session and start the radio normally. Open Settings → Serial console, then choose Firmware & Backup → Read current firmware versions in CPS. The query works with a read-only bridge and requires no firmware file or MENU hold. Older controllers may only expose cached HF6853 data, which CPS labels as cached. New controllers report their build even if HF6853 does not reply.

## 主控备份与刷写 / Controller backup and flashing

步骤 1 通过 PTT 安装主控 Dumper，会覆盖原主控应用。请先另存可恢复的完整应用文件。步骤 2 的 ZIP 只含已勾选的主控侧区域和清单。步骤 3 刷入主控应用。步骤 4 从 `spi-nor.bin` 提取码表，按当前协议核对后写回。上述操作不更新基带。

Step 1 replaces the controller application with the Dumper. Keep a complete application file for recovery first. Step 2 saves only the selected controller regions and a manifest. Step 3 installs a controller application. Step 4 extracts codeplug data from `spi-nor.bin` for review. All four steps leave the HF6853 unchanged.

## HF6853 基带备份与差分升级 / Baseband backup and update

[中文操作说明](../hf685x/README_ZH.md#如何使用差分补丁) · [English instructions](../hf685x/README.md#applying-a-binary-patch)

断开写频连接，选择「固件与备份 → HF6853」并提供指定的原厂 BIN。正常开机进入「设置 → 串口调试」，按向导提示长按四点菜单键确认。备份会临时安装读取程序，即使中止也要按向导恢复。多模式升级先检查 8 个扩展扇区，仅写空白扇区，遇到未知内容会停止。写入扩展后按提示再次长按菜单键 2 秒，核验通过后重写整个应用区。只读代理无法执行这两项操作。

Disconnect the programming session, choose Firmware & Backup → HF6853 and select the required factory BIN. Boot normally, open Settings → Serial console and hold MENU when prompted. Backup installs a temporary reader. Follow the restore prompts even if you cancel. Multimode updates check eight extension sectors, write only blank sectors and stop on unknown contents. If any are written, hold MENU again for two seconds when prompted. CPS verifies the extension before rewriting the entire application. Both operations require write access.

源码仓库以 `hf685x/patches/hf-delta.js` 为唯一差分源，`web-cps/hf-delta.js` 为相对符号链接。发行包会将其复制成普通文件。若 Git 未还原符号链接，请使用发行包或本机代理。

## 支持范围

- 原厂 1024 个信道槽，每条 48 字节。名称使用 GBK，最多 16 字节。新建占用第一个全 FF 的空槽，默认只收。支持 136–174 MHz 和 400–480 MHz，步进精度 10 Hz。电台仍执行原有禁发限制。
- FM 支持宽窄带、CTCSS 和正反 DCS。DMR 支持色码、时隙、信道 ID、数字联系人、接收组。写频协议 v1 只能填写已有的序号。已有信道可切换到任一可编辑制式。写频协议 v3 支持在「区域管理」页编辑 250 个原厂区域（`Z1–Z250`，每区最多 250 条成员信道，名称使用 GBK 最多 16 字节）。
- 设备设置提供本机与功率、屏幕与按键、FM 模拟和 DMR 数字四组参数。APRS 是独立的信道制式，MDC1200 是 FM 的信令选项。
- v1 处理外置 NOR 主设置扇区 `0x002000–0x002FFF` 和信道区 `0x004000–0x00FFFF`。v2 增加联系人区 `0x05E000–0x091FFF` 和接收组区 `0x0C6000–0x0CAFFF`。v3 增加区域表 `0x01E000–0x03DFFF`（32 个扇区，128 块），保留尾部未用字节。常规写频不写主控程序、Bootloader、字库、校准区或备用设置。修改一个字段仍需擦写其所在的整个 4 KiB 扇区。
- 主设置区的 `0x002EF8–0x002F7F` 存储 MDC 信道开关，`0x002F80–0x002FFF` 存储本机 ID 和 APRS 参数。前者为 UV4M v1，6 字节头后接 128 字节位图（信道 1 对应首字节最低位），末尾附小端 CRC-16/X.25。本机样本中这段为空，其他版本用途未知。仅允许初始化全 FF 或更新已识别的 UV4M v1 或 UV4X v1 记录。原厂 CPS 写回整块设置可能清除扩展。遇到未知格式或校验错误时，网页锁定并原样保留该段。

## 切换信道制式

在「信道管理」选中已有信道，修改右侧「信道制式」。在 FM 和 DMR 间切换保留名称、收发频率、功率、发射限时、收发权限和扫描标记。转为数字 DMR 时请选择发射联系人，检查色码、时隙和接收组。转为模拟 FM 时默认窄带、无亚音、普通语音。

应用前可切回原制式继续编辑草稿。切换制式后检查工作模式、功率和收发权限，写入前可用「还原」撤销编辑。

已有 AM / SSB 记录可以保留原调制并修改基本信息，也可以转为其他可编辑制式。当前机身不支持 AM / SSB 解调。转为 YSF 默认只收。

## 整理信道

- 在「全部信道」选择信道，按上下方向键切换。选择可编辑信道后可点「复制为新信道」，在首个空槽生成只收草稿。复制时会将 APRS 发包模式转为监听。区域内新建或复制会默认加入当前区域，可以在编辑器改选其他区域或不加入。
- 频率联动默认使用「独立收发」，保留项目原有的收发频率。需要联动时选择同频、正差或负差。例如接收 439.50000 MHz，选择负差并输入 5 MHz，发射频率会变为 434.50000 MHz。项目只保存计算后的频率，联动选择仅对本次编辑有效。
- 在左侧选择区域，列表按区域成员顺序显示。「上移」「下移」只调整当前区域顺序。要添加或移除成员，请进入「区域管理」。
- 在「全部信道」中使用「交换编号」会交换相邻信道的物理槽位，原始记录、功率和 MDC/APRS 选择一起移动。删除只清空选中编号。区域和开机记忆仍指向原编号。搜索或筛选时隐藏排序操作。
- 顶部「撤销」「重做」覆盖最近 30 次项目修改，包括批量操作、CSV 导入和排序。可用 Ctrl/Cmd + Z 与 Shift + Ctrl/Cmd + Z，输入框内保留系统撤销。重新打开项目或写入成功后清空历史。

## 草稿、批量操作与 CSV

- 未通过表单校验的内容保留为页面内草稿。点顶部「待修正」返回，修正后应用，或点「还原」丢弃当前草稿。仍有草稿时不能写入或导出。关闭或刷新页面会丢失未导出的内容。页面不会自动写电台。
- 选中一行后按 F2 可改名，双击名称或收发频率可直接编辑，回车提交，Esc 取消。接收频率下有虚线表示可见列表中有相同频率。
- 勾选 可编辑信道可批量修改收发权限、功率、发射限时、扫描、带宽、亚音、色码及时隙，或加入已有区域。空值保持不变，各制式只应用适用字段。表头勾选框选择当前可见的可编辑信道。可将信道拖到左侧区域，或在未筛选的区域内拖到另一行之前。
- 导出 CSV 优先使用勾选行，未勾选时导出当前列表所有 可编辑信道。可用 Ctrl/Cmd + C 复制选中信道，再在信道页用 Ctrl/Cmd + V 打开导入预览。不要在输入框中使用这组信道快捷键。
- 导入接受 UTF-8 逗号分隔文本，最多 1 MB、1024 条记录。首行至少包含 `name,mode,rx`，频率单位为 MHz。DMR 新信道还需要 `contact`。可先导出一份作为模板，列名与可选字段以导出文件为准。CSV 不包含区域、联系人或设备设置，跨项目导入时核实联系人和接收组编号。
- 默认追加到空槽并设为只收，APRS 发包改为监听。勾选按原编号导入需要 `channel`，会覆盖对应槽位且采用 CSV 的收发权限。未提供 `listen` 时按只收处理，未提供 `tx` 时使用接收频率。导入前请检查频率和权限。任一行错误则整批不应用。
- 写入前按类别审查新增、修改和删除的内容，展开项目可对照原值与新值。确认后仍会执行写前比对、分扇区写入和回读校验。

## Experimental digital voice

先刷 v1.0.0 主控。在「固件与备份 → HF6853」选用默认的 **2.1.0.0 多模式**，提供解压后的原厂 `FM100B_V1.2.0.32_20260130.bin`。CPS 校验并在本地合成镜像。下列制式与 DMR、YSF DN 和 APRS 共用同一基带。旧版选项仅供使用 DMR 和 YSF DN 的设备。

Install controller v1.0.0 first. In Firmware & Backup → HF6853, keep the default **2.1.0.0 Multimode** target and select your extracted factory `FM100B_V1.2.0.32_20260130.bin`. CPS verifies and patches it locally. The modes below share one installation with DMR, YSF DN and APRS. The legacy option covers DMR and YSF DN only.

| CSV `mode` | HF6853 | 信道参数 / Channel fields |
| --- | --- | --- |
| `NXDN` | 2.1.0.0 | 4800 · `ran` 0–63, `radioId` and `targetId` 1–65535, `individual` 0 组呼 / group or 1 单呼 / private |
| `P25` | 2.1.0.0 | Phase 1 常规明文组呼 / conventional clear group only · `nac` 三位十六进制 / three hex digits (293), `radioId` 1–16777215, `targetId` 1–65535 |
| `DSTAR` | 2.1.0.0 | DV 直通 / simplex · `myCall`, `urCall` 1–8 (A–Z, 0–9, /), 全呼 / general call `CQCQCQ` |
| `M17` | 2.1.0.0 | Codec 2 3200 明文语音 / clear voice · `can` 0–15, `myCall`, `urCall` 1–9 (A–Z, 0–9, /, ., -), 全呼 / general call `@ALL` |

四种存储信道可共存。收发频率须在同一频段。新建或转入这些模式默认只收，发射前检查本机身份、目的和收发权限。基带不匹配时主控禁止收发。详见[各模式验证范围](../README_ZH.md#模式支持)。

All four modes can share a codeplug. Use the same band for RX and TX. New or converted channels default to RX only. Check identity, destination and TX permission before transmitting. The controller blocks RX and TX on incompatible builds. See [tested capabilities](../README.md#mode-support).

## YSF DN · C4FM

YSF DN 支持直通群呼和实验性中继接入。请先分别升级主控和基带，再写入信道。

1. 选择「数字 YSF · DN」。直通选择「同频」。接入中继时，接收填下行，发射填上行。可选「独立收发」或正负频差，收发须在同一频段。
2. 接收和发射 DG-ID 分别为 00–99。接收 00 接受所有组。只收时呼号可留空，发射时须填 1–10 个英文字母、数字、斜线或连字符。
3. 选择功率和发射限时。新信道默认 60 秒，原有信道保留当前值。写入后按[机身操作说明](../firmware/README_ZH.md#ysf-dn)核对功率和 DG-ID。

YSF DN supports simplex group calls and experimental repeater access. Update both the controller and baseband before programming a channel.

1. Select YSF DN and choose Simplex, Split or a positive or negative shift. For a repeater, set RX to its output and TX to its input in the same band.
2. Set RX and TX DG-ID from 00 to 99. RX 00 accepts all groups. A callsign is optional for RX only. TX requires 1–10 letters, digits, slashes or hyphens.
3. Select power and TX timeout. New channels default to 60 seconds. Existing channels retain their timers. After writing, check [power and DG-ID on the radio](../firmware/README.md#ysf-dn).

CSV 字段 / CSV fields — `mode=YSF`, `ysfCall`, `rxDgid`, `txDgid`. `txTimeout` 使用码表索引，0 关闭，1–3 对应 5、10、15 秒，4–63 对应 30–915 秒，每档 15 秒。The timeout index is 0 for Off, 1–3 for 5, 10 and 15 seconds, then 4–63 for 30–915 seconds in 15-second steps.

## DMR 写频

1. 可在 DMR 信道编辑器点「新建通话组」，添加到项目后会自动选为当前草稿的发射目标。还原信道不会删除这个联系人。也可以在「数字联系人」新建组呼，填写通话组名称和 TG 号。也可建立单呼和全呼联系人。最多 10000 条，每条使用 21 字节。
2. 在「接收组」新建列表并勾选 1 至 32 个组呼。每条 80 字节，信道可选编号 1 至 255，0 表示关闭。
3. 在 DMR 信道选择发射联系人和可选的接收组，填写色码、时隙、频率与本机 ID 或使用全局 ID。新建信道默认只收。列表支持搜索组名和 TG 号。
4. 已使用的联系人和接收组会显示引用位置。先从信道和接收组解除关联再删除。写入前检查变更涉及的引用。更改联系人号码会影响所有使用它的信道。
5. v3 读入 102 个扇区，共 408 个数据块（v2 读入 70 个扇区 / 280 块，v1 读入 52 块）。打开旧项目再读取同一电台时，若原设置及信道完全匹配，程序会补齐通讯录与区域并保留已有修改。

## 区域管理

在「区域管理」页可新建、编辑、删除 `Z1–Z250` 区域（每条 520 字节：前 4 字节为 A/B 记忆槽位、16 字节 GBK 名称、250 个成员信道索引）。右侧支持按编号或名称筛选全部可用信道，勾选加入或移除成员；「固件与备份」中的 `spi-nor.bin` 安全恢复也会一并恢复区域表（需写频协议 v3）。

## 设备设置

读出电台后，选择「设备设置」，修改后点击「应用到项目」。写入前核对变更清单，写入后重启电台。

- 本机 DMR ID 可被信道独立 ID 覆盖。全局功率只影响选择「跟随全局」的信道。
- 背光开关和亮度分别保存，开关关闭或亮度为 0 都会熄灭背光。可以调整对比度、背光时长和自动锁键，长按星号键解锁。两种定时均按机身时间表显示，零档分别为常亮和关闭。
- FM 可调整静噪、邻道抑制门限、麦克风和扬声器增益。增益显示机内档位，建议小幅调整。DMR 静噪单独设置。
- 旧项目没有的新字段沿用原始数据。超出编辑范围的值显示「保留原值」，不改动该项就不会覆盖它。

## 配置 APRS 或 MDC1200

1. 读出电台后，在「信道管理 → 信道制式」选择「APRS」，核对收发频率、功率和收发权限。旧版 FM 下启用 APRS 的信道会自动显示为 APRS，无需重新写频。MDC1200 仍在 FM 的「信令」中选择。
2. 选择 APRS 后会显示「APRS 工作模式」。只想收包时选「仅接收」，无需本机呼号，PTT 禁发。需要发位置或短信时选对应模式，使用「应用信道并设置通信参数」进入本机设置。
3. 填写本机呼号及可选 SSID。转发路径留空为直发，最多配置两跳。位置可输入十进制度转换，南纬和西经为负，也可直接填写 APRS 位置与符号。短信需填写目标呼号与正文。呼号、路径、位置、短信内容是共用参数，修改会影响所有相应信道。
4. 点击「应用到项目」，从关联信道返回检查。可在信道列表筛选 APRS 或 MDC。点击「写入电台」并核对更改，写入完成后重启配套固件。只收信道或缺少必要参数时不能写入 APRS 发射配置。
5. 主屏收到有效报文会弹出提示。通过「APRS 列表」查看台站和消息，按绿键切换工作模式。按住 PTT 发一包，发射灯熄灭后即可松开，提前松开会中止。位置为手填固定值，不自动定位或定时广播。

配套主控和 HF6853 多模式基带可在发包后直接回到接收。空口继续使用 FM 上的 Bell 202，速率 1200 波特。旧版基带仍由主控发包。CSV 使用 `mode=APRS`，`aprs` 取 2、3、4，依次对应位置、短信、仅收。旧版 FM 数据模式仍可导入。

Select **APRS** in Channels. Existing APRS entries load automatically. Choose RX only, Position or Message, and configure the station profile before enabling TX. With the multimode baseband, hold PTT for one packet. RX resumes automatically.

扩展格式在主设置区。可选路径 UV4D 位于 `0x002400–0x00241F`。UV4A 位于 `0x002420–0x0027FF`，前 520 字节含 6 字节头、每信道 4 位的模式表与小端 CRC-16/X.25。0 沿用 UV4M，其余 1–5 依次表示普通话音、MDC、发位置、发短信、仅收 APRS。后续 118 条记录供机身追加模式变更。CPS 修改任一信道的数据模式后写回会合并记录。设备只会向已确认为空白的记录追加数据。

## 功率设置

在「设备设置 → 全局用户功率」中选择低、高或超低档。信道可选择固定档位或「跟随全局」。全局设置只影响跟随信道，VFO 独立。旧信道沿用原有码表。保持只收的信道仍禁止发射。超低档的实际输出待测。

机身菜单保存的修改可以读回。设置区 `0x002800–0x002EF7` 保留给 UV4P v1，前 520 字节为 6 字节头、512 字节功率表和小端 CRC-16/X.25。每个信道占 4 位，奇数信道号在低位，0 沿用原厂，1 至 3 依次指定低、高、超低，4 跟随全局。空白表沿用原厂档位，全局默认为低。

后续 316 条机身记录各含一个小端 16 位值和 CRC-16/X.25。信道记录为 `0xA000 | 跟随位 << 12 | 档位 << 10 | 零基槽号`，跟随时同步更新全局档位。独立的全局记录为 `0xC000 | 档位`。档位按 0、1、2 表示低、高、超低。网页编辑扩展功率时会合并记录，也可以在「设备设置 → 机身功率记录」主动整理。写入后需重启配套固件。未知格式或校验错误的扩展区原样保留。旧版固件无法识别扩展功率，可能使用原厂档位。

## 协议与测试

串口 115200 8N1，每帧带八位累加和。连接后使用 0x34 控制帧协商 Web CPS 版本和写权限。读取使用 0x52 与绝对块号。开始写前重新比对所有变更扇区。每个扇区先用子命令 0x12 提交 CRC，再用 0x90（设置）、0x91（信道）、0x93（区域，v3）、0x94（联系人）或 0x95（接收组）提交连续四个 1 KiB 相对块。CRC 使用反射多项式 0x8408，初值为 0xFFFF 异或 NOR 物理扇区编号，结果取反。固件校验通过后才擦写，逐页验证，网页随后重新读取整个扇区比对。

在仓库根目录运行 `python3 web-cps/tests/run.py`，可用环境变量 `CHROME` 指定浏览器可执行文件。测试在临时目录打开同一页面，用模拟串口检查交互、写入保护和回读异常，无需连接电台。

运行 `python3 -B -m unittest discover -s web-cps/tests` 检查本机代理。给两套测试设置环境变量 `HF_STOCK` 指向本地原厂 BIN 后，可验证差分和模拟升级。浏览器测试可另外设置 `HF_STREAM`、`HF_STREAM2` 和 `HF_STREAM_MULTI`，分别指向原厂版、2.0.0.0 和多模式版读取程序的双遍模拟串口记录，验证备份和恢复。测试不需要实机，勿提交这些文件。

## 排查连接

若提示握手前持续收到数据或握手超时（0/1 字节），先确认电台在「等待连接」，关闭其他串口程序。macOS 上的 PL2303 可能在电台重启后重复输出一段数据或完全不响应。此时建议改用上面的本机串口入口。

如果电脑上有多条编程线，或希望继续使用已经打开的页面，在仓库根目录运行 `python3 firmware/tools/flash.py reconnect --port /dev/cu.usbserial-2010`，按实际串口名替换。此命令临时断开该 USB 编程线，传输期间不要运行。重连后直接在网页点击「连接并读取」。

网页仅在读取一个块、800 毫秒内完全没收到回复时才重发同一读取请求，最多四次。已收到部分数据、校验错误、握手或写入失败时停止。网页会显示失败的阶段、块号或已接收字节数。

核对实机链路时，使用带 UVRX 诊断功能的固件。断开网页，电台进入「设置 → 电脑写频」，运行下面的命令。检测程序不重试，不写入电台，也不保存或打印信道内容。

```sh
python3 firmware/tools/cps_check.py --port /dev/cu.usbserial-2010 --rounds 2 --burst
```

`--burst` 先连续发 200 个版本查询，测试 1000 字节连续接收。每轮读取并校验 52 个块。诊断用控制子命令 0x13，返回 UVRX、11 个小端 32 位计数和一字节累加和。计数从进入电台 CPS 页面起累计。

- `rx_bytes`、`blocks`、`errors`、`partial`、`tx_fail` 分别记录解析器收到的字节、已发出的完整读取块、协议错误、超时丢弃的残帧和数据块发送失败。
- `overrun`、`line_error`、`ring_full`、`peak` 分别记录 UART 硬件溢出、线路错误标志、接收队列满和队列最高占用。
- `copy_overlaps`、`copy_peak` 统计 CPS 页面每次循环首次复制射频任务请求时，收到至少两个字节的次数和单次最大字节数。它们反映中断与临界区的重叠，不能直接当作丢包数。

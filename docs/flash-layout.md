# DM-UV4R Flash Memory Layout & Protection Rules / 闪存地址图与保护规则

[English](#english) · [中文](#中文)

---

<a id="english"></a>
## English

**The two NOR chips use independent byte offsets.** The tables below describe the AT32F423 and its 16 MiB SPI NOR. See the [HF6853 map](../hf685x/README.md#flash-map) for the separate baseband NOR (2 MiB on the test radio). Identical offsets on these chips refer to different data.

| Operation | Storage affected | Backup scope |
| --- | --- | --- |
| PTT controller update or Dumper installation | AT32 application at `0x08002800–0x0803FFFF` | The controller Dumper reads the installed application and controller memories listed below |
| Codeplug programming | Selected sectors on the controller SPI NOR | A CPS project contains codeplug data only |
| HF6853 backup or update | Baseband NOR application at `0x011000–0x185FFF` | Separate HF6853 ZIP. Backup temporarily replaces two sectors. Multimode updates check the extension at `0x187000–0x18EFFF` (write blank sectors only) and rewrite all 373 application sectors |

The HF6853 ZIP contains a capture with the reader installed and a derived image with those two sectors replaced from a known reference. Neither file is an update package. The baseband boot region, RF records and environment are outside the write range.

### Protected Regions (Read-Only — NEVER Erase or Overwrite)

| Storage | Address Range (inclusive) | Size | Contents | Policy |
| --- | --- | ---: | --- | --- |
| AT32F423 Internal Flash | `0x08000000–0x080027FF` | 10 KiB (sectors 0–4) | Stock radio Bootloader (handles PTT upgrade mode and application handoff) | **Read-only.** Never erase or write. |
| AT32F423 System Boot Memory | `0x1FFFA400–0x1FFFF3FF` | 20 KiB | Chip built-in BOOT0/ISP bootloader | **Read-only.** Never erase or write. |
| External SPI NOR | `0x000000–0x001FFF` | 8 KiB (two 4 KiB copies) | **Factory RF calibration** (primary + backup copy, magic `0x9A`) | **Read-only.** Unique per radio; loss is irreversible without backup. |
| External SPI NOR | `0x164000–0x251FFF` | 952 KiB | Pinyin pronunciation table (`0x164000–0x187117`), input candidates (`0x188000–0x19BFFF`), and GBK bitmap fonts (`0x19C000–0x251FFF`) | **Read-only.** Required for Chinese/ASCII UI rendering. |

> [!CAUTION]
> Never perform a full-chip erase or full-chip image restore on the external SPI NOR or MCU Flash. Always back up the radio before flashing custom firmware.

### Writable / Application Regions

| Storage | Address Range (inclusive) | Size | Contents & Notes |
| --- | --- | ---: | --- |
| AT32F423 Internal Flash | `0x08002800–0x0803FFFF` | 246 KiB (sectors 5–127) | Application area erased and written by the stock PTT upgrade bootloader (`0x39`/`0x57` protocol). Web CPS requires an 8-byte-aligned initial MSP with `0x20000000 < MSP < 0x2000C000`. |
| External SPI NOR | `0x002000–0x002FFF` | 4 KiB | Primary settings sector (also holds Web CPS / firmware extension records UV4D/UV4A/UV4P/UV4M/UV4X in unused space). |
| External SPI NOR | `0x004000–0x00FFFF` | 48 KiB | 1024 channel slots (48 bytes each). Mode 2 covers YSF DN and experimental digital voice. Byte 1 tags 0xD1–0xD4 select NXDN, P25, D-STAR and M17 respectively. Bytes 30–31 store the little-endian CRC16 of bytes 0–29. |
| External SPI NOR | `0x01C000–0x01CFFF` | 4 KiB | VFO A/B and radio state. Saved on the radio, outside Web CPS codeplug writes. |
| External SPI NOR | `0x01E000–0x03DFFF` | 128 KiB | 250 zone records, 520 bytes each, plus reserved space (Web CPS v3). |
| External SPI NOR | `0x05E000–0x091FFF` | 208 KiB | DMR contacts (Web CPS v2+). |
| External SPI NOR | `0x0C6000–0x0CAFFF` | 20 KiB | DMR RX groups (Web CPS v2+). |
| External SPI NOR | `0x0D6000–0x0DDFFF` | 32 KiB | SMS presets & drafts. |
| External SPI NOR | `0x14A000–0x14BFFF` | 8 KiB | Custom firmware power-off channel resume log (`CH1`, verified blank `0xFF` on stock samples; firmware refuses writes if unknown data is present). |
| External SPI NOR | `0x352000–0x3EFFFF` | 632 KiB | Voice prompt audio samples (replaceable if needed). |

### What a Dumper Backup Saves

The controller Dumper reads the following regions when all are selected in Web CPS. The ZIP excludes the baseband NOR.

1. `mcu-flash.bin` (256 KiB) captures the controller from `0x08000000`, including the 10 KiB bootloader. PTT installation of the Dumper has already replaced the previous application. Save a complete application HEX before installing it. Never use a full-chip archive or a single-sector repair file for PTT.
2. `spi-nor.bin` (typically 16 MiB): Complete external SPI NOR contents — **RF calibration**, **GBK fonts/pinyin**, voice prompts, channels, contacts, SMS, and settings.
3. `at32-boot-memory.bin` (20 KiB): AT32 system boot memory (`0x1FFFA400–0x1FFFF3FF`).
4. `at32-user-data.bin` (512 B): AT32 user system data / option bytes (`0x1FFFF800–0x1FFFF9FF`).
5. `backup.json`: 96-bit MCU UID, SPI NOR JEDEC ID, sizes, and SHA-256 checksums.

> [!NOTE]
> The PTT upgrade path only updates the MCU application area (`0x08002800–0x0803FFFF`). The controller SPI NOR and HF6853 stay unchanged. Codeplug restore is a separate operation limited to settings, channels, zones, contacts and RX groups supported by the programming protocol.

---

<a id="中文"></a>
## 中文

**两颗 NOR 芯片独立编址。** 下表描述 AT32F423 和主控侧的 16 MiB SPI NOR。基带侧另有一颗 NOR，样机容量 2 MiB，详见 [HF6853 地址表](../hf685x/README_ZH.md#flash-地址表)。两颗芯片上的相同偏移对应不同数据。

| 操作 | 写入范围 | 备份范围 |
| --- | --- | --- |
| PTT 升级主控或安装 Dumper | AT32 应用区 `0x08002800–0x0803FFFF` | 主控 Dumper 读取安装后的应用和下文列出的主控存储 |
| 电脑写频 | 主控 SPI NOR 中选定的码表扇区 | CPS 项目仅含码表相关数据 |
| HF6853 备份或升级 | 基带 NOR 应用区 `0x011000–0x185FFF` | 独立基带 ZIP。备份时临时替换两个扇区，多模式升级先检查扩展区 `0x187000–0x18EFFF`（只写空白扇区），再重写全部 373 个应用扇区 |

基带 ZIP 中的实读镜像包含临时读取程序，推导镜像用已知参考内容替换了这两个扇区。两者均不能作为升级包。基带引导区、RF 记录和环境区不在写入范围内。

### 受保护区域（保持只读，禁止擦除或写入）

| 存储介质 | 地址范围（含两端） | 长度 | 内容 | 规则 |
| --- | --- | ---: | --- | --- |
| AT32F423 片内 Flash | `0x08000000–0x080027FF` | 10 KiB（扇区 0–4） | 电台 Bootloader 分区（负责 PTT 升级与引导应用） | **只读**，禁止擦除或写入。 |
| AT32F423 系统启动存储器 | `0x1FFFA400–0x1FFFF3FF` | 20 KiB | 芯片自带的 BOOT0/ISP 固件 | **只读**，禁止擦除或写入。 |
| 外置 SPI NOR | `0x000000–0x001FFF` | 8 KiB（主备各 4 KiB） | **整机射频校准主副本与备份**（标记 `0x9A`） | **只读**，一机一校，丢失且无备份将不可恢复。 |
| 外置 SPI NOR | `0x164000–0x251FFF` | 952 KiB | 拼音读音表（`0x164000–0x187117`）、候选字表（`0x188000–0x19BFFF`）与 GBK 点阵字库（`0x19C000–0x251FFF`） | **只读**，界面中文/ASCII 渲染依赖此区。 |

> [!CAUTION]
> 避免对外置 SPI NOR 或主控全片执行整片擦除或整片镜像恢复。刷写任何自定义固件前，请务必完成备份并妥善保存。

### 可写与应用区域

| 存储介质 | 地址范围（含两端） | 长度 | 说明 |
| --- | --- | ---: | --- |
| AT32F423 片内 Flash | `0x08002800–0x0803FFFF` | 246 KiB（扇区 5–127） | 主控应用区。普通 PTT 升级仅擦写此范围。Web CPS 要求应用初始 MSP 满足 `0x20000000 < MSP < 0x2000C000` 且 8 字节对齐。 |
| 外置 SPI NOR | `0x002000–0x002FFF` | 4 KiB | 主设置扇区（空余区保存 Web CPS / 固件扩展功率与数据模式记录）。 |
| 外置 SPI NOR | `0x004000–0x00FFFF` | 48 KiB | 1024 信道槽（每槽 48 字节）。模式 2 包含 YSF DN 和实验数字语音。偏移 1 的 0xD1–0xD4 依次表示 NXDN、P25、D-STAR、M17。偏移 30–31 保存前 30 字节的 CRC16（小端）。 |
| 外置 SPI NOR | `0x01C000–0x01CFFF` | 4 KiB | VFO A/B 和工作状态。由机身保存，不在 Web CPS 写频范围内。 |
| 外置 SPI NOR | `0x01E000–0x03DFFF` | 128 KiB | 250 个区域，每条 520 字节，保留尾部空余空间（Web CPS v3）。 |
| 外置 SPI NOR | `0x05E000–0x091FFF` | 208 KiB | 数字联系人（Web CPS v2+）。 |
| 外置 SPI NOR | `0x0C6000–0x0CAFFF` | 20 KiB | 数字接收组（Web CPS v2+）。 |
| 外置 SPI NOR | `0x0D6000–0x0DDFFF` | 32 KiB | 短信预设与草稿。 |
| 外置 SPI NOR | `0x14A000–0x14BFFF` | 8 KiB | 固件断电选台恢复记录（`CH1`，仅初始化空白扇区或续写已识别的记录，遇到未知格式停止写入）。 |
| 外置 SPI NOR | `0x352000–0x3EFFFF` | 632 KiB | 本地提示语音（可按需替换）。 |

### Dumper 备份包含的主要内容

在 Web CPS 中勾选全部区域后，主控 Dumper 备份包含以下文件，不含基带 NOR。

1. `mcu-flash.bin`（256 KiB）从 `0x08000000` 开始，包含本机 10 KiB Bootloader。通过 PTT 安装 Dumper 已覆盖原主控应用，请在安装前另存可恢复的完整应用 HEX。禁止将全片归档或仅含一个扇区的修复文件交给 PTT 刷写。
2. `spi-nor.bin`（常见 16 MiB）：外置 SPI NOR 整片数据——包含**出厂射频校准**、**GBK 字库与拼音表**、提示语音、信道、联系人、短信与设置。
3. `at32-boot-memory.bin`（20 KiB）：AT32 系统启动存储器（`0x1FFFA400–0x1FFFF3FF`）。
4. `at32-user-data.bin`（512 B）：AT32 用户系统数据（`0x1FFFF800–0x1FFFF9FF`）。
5. `backup.json`：96 位芯片 UID、SPI NOR JEDEC ID、各区大小与 SHA‑256 校验值。

> [!NOTE]
> 普通 PTT 升级仅处理主控应用区，不会修改 Bootloader、外置 SPI NOR 或 HF6853 基带 NOR。恢复码表时，Web CPS 仅写回已知可写的设置、信道、区域、联系人和接收组扇区，始终保持校准区与字库区只读。

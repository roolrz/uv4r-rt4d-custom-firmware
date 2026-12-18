# DM-UV4R Flash Memory Layout & Protection Rules / 闪存地址图与保护规则

[English](#english) · [中文](#中文)

---

<a id="english"></a>
## English

This document summarizes the verified memory layout and mandatory protection boundaries for flashing, backing up, and restoring a DM-UV4R radio (AT32F423 MCU + external 16 MiB SPI NOR + HF6853 digital module).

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
| AT32F423 Internal Flash | `0x08002800–0x0803FFFF` | 246 KiB (sectors 5–127) | Application area erased and written by the stock PTT upgrade bootloader (`0x39`/`0x57` protocol). Requires an aligned initial MSP strictly below `0x2000C000`. |
| External SPI NOR | `0x002000–0x002FFF` | 4 KiB | Primary settings sector (also holds Web CPS / firmware extension records UV4D/UV4A/UV4P/UV4M in unused space). |
| External SPI NOR | `0x004000–0x00FFFF` | 48 KiB | 1024 channel slots (48 bytes each). |
| External SPI NOR | `0x05E000–0x091FFF` | 208 KiB | DMR contacts (Web CPS v2). |
| External SPI NOR | `0x0C6000–0x0CAFFF` | 20 KiB | DMR RX groups (Web CPS v2). |
| External SPI NOR | `0x0D6000–0x0DDFFF` | 32 KiB | SMS presets & drafts. |
| External SPI NOR | `0x14A000–0x14BFFF` | 8 KiB | Custom firmware power-off channel resume log (`CH1`, verified blank `0xFF` on stock samples; firmware refuses writes if unknown data is present). |
| External SPI NOR | `0x352000–0x3EFFFF` | 632 KiB | Voice prompt audio samples (replaceable if needed). |

### What a Dumper Backup Saves

When backing up via the read-only dumper (`dumper-restorer` or Web CPS **Firmware & Backup**):

1. `mcu-flash.bin` (256 KiB): Full MCU Flash starting at `0x08000000`, capturing the **10 KiB Bootloader** (`0x08000000–0x080027FF`). If the dumper was installed via PTT upgrade mode, the application area `0x08002800–0x0803FFFF` holds the dumper; to restore stock firmware later, flash your own stock V3.16 application `.hex` (`restore-app.hex`) via PTT mode.
2. `spi-nor.bin` (typically 16 MiB): Complete external SPI NOR contents — **RF calibration**, **GBK fonts/pinyin**, voice prompts, channels, contacts, SMS, and settings.
3. `at32-boot-memory.bin` (20 KiB): AT32 system boot memory (`0x1FFFA400–0x1FFFF3FF`).
4. `at32-user-data.bin` (512 B): AT32 user system data / option bytes (`0x1FFFF800–0x1FFFF9FF`).
5. `backup.json`: 96-bit MCU UID, SPI NOR JEDEC ID, sizes, and SHA-256 checksums.

> [!NOTE]
> The PTT upgrade path only updates the MCU application area (`0x08002800–0x0803FFFF`). The HF6853 digital module has an independent firmware and upgrade path that is **not** touched by MCU PTT flashing.

---

<a id="中文"></a>
## 中文

本文汇总 DM‑UV4R（主控 AT32F423 + 外置 16 MiB SPI NOR + HF6853 数字模块）经过核对的存储布局与实机刷写、备份、恢复保护规则。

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
| AT32F423 片内 Flash | `0x08002800–0x0803FFFF` | 246 KiB（扇区 5–127） | 主控应用区。普通 PTT 升级仅擦写此范围。Bootloader 要求应用初始 MSP 满足 `0x20000000 ≤ MSP < 0x2000C000` 且 8 字节对齐。 |
| 外置 SPI NOR | `0x002000–0x002FFF` | 4 KiB | 主设置扇区（空余区保存 Web CPS / 固件扩展功率与数据模式记录）。 |
| 外置 SPI NOR | `0x004000–0x00FFFF` | 48 KiB | 原厂 1024 信道槽（每槽 48 字节）。 |
| 外置 SPI NOR | `0x05E000–0x091FFF` | 208 KiB | 数字联系人（Web CPS v2）。 |
| 外置 SPI NOR | `0x0C6000–0x0CAFFF` | 20 KiB | 数字接收组（Web CPS v2）。 |
| 外置 SPI NOR | `0x0D6000–0x0DDFFF` | 32 KiB | 短信预设与草稿。 |
| 外置 SPI NOR | `0x14A000–0x14BFFF` | 8 KiB | 固件断电选台恢复记录（`CH1`，仅当确认原扇区全为 `0xFF` 时才写入）。 |
| 外置 SPI NOR | `0x352000–0x3EFFFF` | 632 KiB | 本地提示语音（可按需替换）。 |

### Dumper 备份包含的主要内容

通过只读 Dumper（`dumper-restorer` 或 Web CPS「固件与备份」页）导出的完整备份包含：

1. `mcu-flash.bin`（256 KiB）：从 `0x08000000` 读取的主控片内 Flash，完整保留本机 **10 KiB Bootloader**。若通过 PTT 升级模式刷入 Dumper，应用区 `0x08002800–0x0803FFFF` 为 Dumper 内容；日后恢复原厂系统时，在 PTT 升级模式下刷入自行准备的原厂 V3.16 应用 `.hex`（或 `restore-app.hex`，切勿选含 Bootloader 的全片 `mcu-rebuilt.hex`）。
2. `spi-nor.bin`（常见 16 MiB）：外置 SPI NOR 整片数据——包含**出厂射频校准**、**GBK 字库与拼音表**、提示语音、信道、联系人、短信与设置。
3. `at32-boot-memory.bin`（20 KiB）：AT32 系统启动存储器（`0x1FFFA400–0x1FFFF3FF`）。
4. `at32-user-data.bin`（512 B）：AT32 用户系统数据（`0x1FFFF800–0x1FFFF9FF`）。
5. `backup.json`：96 位芯片 UID、SPI NOR JEDEC ID、各区大小与 SHA‑256 校验值。

> [!NOTE]
> 普通 PTT 升级仅处理主控应用区，不会修改 Bootloader、外置 SPI NOR 或 HF6853 数字模块内部固件。恢复码表时，Web CPS 仅写回已知可写的设置/信道/通讯录扇区，始终保持校准区与字库区只读。

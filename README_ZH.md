# DM‑UV4R 自定义固件、Web CPS 与工具链

[English](README.md) · [中文说明](README_ZH.md)

[![License: MITNC-1.0](https://img.shields.io/badge/License-MITNC--1.0-red.svg)](LICENSE)
[![declauded](https://raw.githubusercontent.com/delip/declauded/main/declauded.svg)](https://github.com/delip/declauded)

面向 **DM‑UV4R** 手持对讲机（AT32F423 + BK4819 + HF6853 + 16 MiB 外置 SPI NOR）的源码公开 FreeRTOS 固件、本地静态网页写频与刷机/备份工具（Web CPS）、只读 Flash 转储器，以及 HF685x 数字模块离线研究工程。

![DM-UV4R 自定义固件界面预览（中文）](docs/images/ui-preview-zh.png)

*128×64 实机渲染预览（上排：DMR 信道待机与 11 格 S1–S9+20 / dBm S 表、FM VFO 待机、独立 DMR 来话界面；下排：图标轮播主菜单、DMR 呼叫目标拨号页、屏幕与按键 / 语言设置）。*

> [!WARNING]
> **开发状态与免责声明 — 刷机前请务必阅读**
>
> - **开发进行中**：本仓库全部四个子工程目前均**尚未全部完工**。实验性 DMR 超低功率、部分边角场景及不同硬件批次兼容性仍需更多实机验证。
> - **先备份再刷机**：刷写固件存在硬件风险（断电、USB 转串口线不稳定、硬件批次差异等）。**刷写任何自定义固件前，请务必先完整备份外置 SPI NOR（尤其是出厂射频校准 `0x000000–0x001FFF` 与字库 `0x164000–0x251FFF`）和本机 Bootloader。** 详见 [Flash 地址图与保护规则](docs/flash-layout.md)。
> - **无担保与合规声明**：本项目采用 **MITNC-1.0**（`LicenseRef-MITNC-1.0`，MIT + No Claude 源码可用协议），按“原样”提供，不附带任何明示或暗示担保。请严格遵守当地业余无线电法律法规（频段、功率、数字/数据包发射许可等）。
> - **不含原厂闭源资源**：本源码仓库**不包含**任何原厂固件镜像、实机转储备份、声码器二进制或反汇编输出。
> - **发布包版本严格匹配**：GitHub Release 发布的压缩包内同时打包了**同一版本匹配**的 Web CPS（写频 + Dumper 备份 + 固件刷写/恢复）与编译好的自定义固件、Dumper 二进制。不同版本之间不保证跨版本兼容，请配套使用。

## 仓库结构

| 目录 | 说明 | 状态 |
| --- | --- | --- |
| [`firmware/`](firmware/) | 面向 AT32F423（`0x08002800` 启动）的独立 FreeRTOS V11.3.0 固件，支持模拟 FM、DMR（HF6853，支持信道与 VFO 数字模式）、目录化中/英文 i18n 语言包、128×64 标准主屏（11 格 S1–S9+20 信号条 + dBm RSSI、左右软键条与独立来话/发射通话界面）、带数字直达键的图标轮播主菜单、单选设置页和模拟信令选择、断电恢复信道与语言偏好、三级/全局功率、实机验证的 1200 baud Bell 202 APRS 收发（Mic-E 坐标解析、八重洲风格弹窗、台站列表与消息列表）、MDC1200、缓存加速 DMR 呼叫记录、DMR 短信浏览、USART6 调试终端和 PTT 烧录工具。 | 开发中 |
| [`web-cps/`](web-cps/) | 零前端依赖中英双语静态网页写频工具（支持浏览器 Web Serial 及 Python 本机串口代理 `local.py`，兼容 Web CPS v1/v2/v3）。支持 FM/DMR 信道、区域管理（`Z1–Z250`）、数字联系人、接收组、设备设置、MDC1200/APRS 配置，并内置**「固件与备份」**向导（刷入 Dumper → 读取全量 ZIP 备份 → 刷写/恢复固件 → 从 `spi-nor.bin` 安全恢复码表）。 | 开发中 |
| [`dumper-restorer/`](dumper-restorer/) | 仅占 2 KiB（`0x08002800–0x08002FFF`）的只读转储固件与 Python 备份/合并工具，用于读取主控 Flash（含 10 KiB Bootloader）、AT32 系统启动区、用户系统数据与整片外置 SPI NOR。 | 可用 |
| [`hf685x/`](hf685x/) | 配套 HF685x（FM100B V1.2.0.32）数字模块的离线拆解、模块化重建与 M17 基带实验。**仅供离线研究与 QEMU 仿真，严禁直接刷机。** | 离线研究 WIP |
| [`docs/flash-layout.md`](docs/flash-layout.md) | 已核对的 AT32F423 与外置 SPI NOR 存储布局、只读保护边界和备份清单说明。 | 参考文档 |
| [`tools/release.py`](tools/release.py) | 从源码编译自定义固件与 Dumper，并打包版本匹配的独立发布包（含 Web CPS）。 | 发布工具 |

## 使用发布包（推荐普通用户）

每次发布生成的压缩包（`dmuv4r-<version>.zip`）内置同一版本匹配的：
- `web-cps/`：静态网页写频与刷机工具，已预装匹配版本的自定义固件与 Dumper（自动校验 SHA‑256）。
- `firmware/` 与 `dumper/`：原始 `.bin`/`.hex` 产物与 `SHA256SUMS.txt`。
- `docs/flash-layout.md` 与 `LICENSE`。

操作流程：
1. 在桌面 Chrome / Edge 打开 `web-cps/index.html`；**macOS + PL2303 编程线用户请直接双击 `web-cps/reconnect.command` 或运行 `python3 web-cps/local.py`**（Chrome Web Serial 在 macOS 上调用 `IOSSIOSPEED` 会导致内置 PL2303 驱动波特率错乱假死，`local.py` 使用标准 POSIX `termios` 且自动恢复 PL2303）。
2. 切换到**「固件与备份」**页，仔细阅读免责声明与备份内容说明。
3. 按三步向导操作：
   - **步骤 1（刷写 Dumper）**：关机 → 按住 PTT 开机 → 绿灯亮起后松开 PTT → 点击刷写配套 Dumper。
   - **步骤 2（读取备份）**：关机后正常开机（不按 PTT）→ 确认绿灯短闪（黑屏正常）→ 连接 Dumper 读取并下载完整 `.zip` 备份包（含 `backup.json`、`mcu-flash.bin`、`at32-boot-memory.bin`、`at32-user-data.bin`、`spi-nor.bin`）。
   - **步骤 3（刷写/恢复固件）**：再次进入 PTT 升级模式 → 刷写配套构建的自定义固件；或选择本地 `.bin`/`.hex`（如自行准备的原厂 V3.16 应用 `.hex` 恢复原厂系统）。

> [!IMPORTANT]
> 切勿刷入从 `0x08000000` 起始的全片 HEX（如 `mcu-rebuilt.hex`）。Web CPS 在刷写前会强制校验应用地址为 `0x08002800`、长度不超过 246 KiB、且初始 MSP 严格小于 `0x2000C000`。

## 从源码编译与测试

环境依赖：**Arm GNU Toolchain**（`arm-none-eabi-gcc`）、**GNU Make**、**Python 3**、**QEMU**（`qemu-system-arm`），运行 Web CPS 浏览器测试需 **Chrome / Chromium**。

```sh
# 编译并测试主控固件（主机单测 + QEMU 冒烟与 UI 测试）
make -C firmware all test qemu-smoke

# 编译并测试只读 Dumper
make -C dumper-restorer all test

# 运行 Web CPS 本机串口测试与无头浏览器测试
python3 -B -m unittest discover -s web-cps/tests -p 'test_*.py'
python3 -B web-cps/tests/run.py

# 运行 HF685x 容器与边界单元测试（无需原厂包）
make -C hf685x test

# 在 dist/ 构建完整且版本匹配的发布包
make release
```

首次编译 `firmware` 会自动拉取固定提交的 [FreeRTOS Kernel V11.3.0](https://github.com/FreeRTOS/FreeRTOS-Kernel) 与 [Artery AT32F423 固件库](https://github.com/ArteryTek/AT32F423_Firmware_Library)。离线编译可传入 `FREERTOS=/路径/FreeRTOS-Kernel AT32=/路径/AT32F423_Firmware_Library`。

## 许可证与第三方声明

本项目采用 **MIT + NO CLAUDE License (`MITNC-1.0`)**（`LicenseRef-MITNC-1.0`；上游：[the-shop/mitnc](https://github.com/the-shop/mitnc)），全文见 [LICENSE](LICENSE)。

- **源码可用（Source-Available），非 OSI 开源协议**：`MITNC-1.0` 赋予除 **Anthropic, PBC**（及其关联方、爬虫、训练/评测流水线、产品与内部研究模型）以外的所有人 MIT 风格的宽松使用、修改、分发与商用权限（`NC` 指 **No Claude**，并非禁止商用）。独立第三方用户仍可按自身意愿自由选用工具，但该使用不向 Anthropic 授予任何权利。

构建时自动拉取的第三方依赖仍遵循各自许可证：
- **FreeRTOS Kernel**：MIT 许可证（[上游 LICENSE](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/9b777ae5c5b8e9e456065a00294d1e5f5f9facf5/LICENSE.md)）
- **Artery AT32F423 Firmware Library**：Clear BSD / Artery 版权声明（[上游 LICENSE](https://github.com/ArteryTek/AT32F423_Firmware_Library/blob/a60472b248c39034f111ac17e7b1286549594435/LICENSE)）
- 硬件引脚与射频寄存器资料交叉参考了社区公开资料，包括 [OpenRTX (RT-4D)](https://github.com/OpenRTX/OpenRTX)、[uv-k5-firmware-custom](https://github.com/OneOfEleven/uv-k5-firmware-custom) 与 BK4819 寄存器文档。

# DM-UV4R 主控固件、HF6853 重构基带与 Web CPS

[English](README.md) · [中文说明](README_ZH.md)

[![License: MITNC-1.0](https://img.shields.io/badge/License-MITNC--1.0-red.svg)](LICENSE)
[![declauded](https://raw.githubusercontent.com/delip/declauded/main/declauded.svg)](https://github.com/delip/declauded)

AT32F423 主控运行 FreeRTOS，负责面板、模拟 FM、信令和写频。HF6853 负责数字语音和 APRS，其固件基于原厂 FM100B 重构，保留原厂 AMBE 声码器。

## 模式支持

**主控 v1.0.0 搭配 HF6853 多模式基带 2.1.0.0。** 所有制式可共用一份写频配置，切换信道即可换制式，无需重刷基带。除 DMR 外均为实验性功能（Experimental）。直通实测仅代表已测试的设备组合。

| 模式 | 状态 | 收发范围与限制 |
| --- | --- | --- |
| DMR | 支持 | 直通和中继，组呼和单呼，支持存储信道和 VFO |
| YSF / C4FM DN | 实验性 | 存储信道，已与 FTX-1 实测直通语音和呼号显示。已实现异频中继接入，实际中继互通待验证。不支持 VW 或 WIRES-X |
| NXDN 4800 | 实验性 | 已实测直通收发，支持 RAN、组呼和单呼。可设置异频，中继互通待验证 |
| D-STAR DV | 实验性 | 仅直通，已与 Icom 实测双向语音。可设 MY / UR，不支持 RPT1、RPT2 或网关路由 |
| P25 Phase 1 | 实验性 | 常规明文组呼，仅离线验证收发。未验证实机互通，不支持集群或 Phase 2 |
| M17 | 实验性 | Codec 2 3200 明文语音、CAN 和呼号，仅离线验证收发。未验证实机互通，不支持网关 |
| 模拟 FM | 实验性 | 存储信道和 VFO 收发，支持 CTCSS / DCS |
| MDC1200 | 实验性 | FM 信道内的 ID 信令收发，按信道启用 |
| APRS | 实验性 | 独立信道，基带负责 Bell 202 1200 波特收发，支持位置和短消息 |

先刷主控，再按[基带向导](hf685x/README_ZH.md#如何使用差分补丁)使用自备的原厂 BIN 单独升级基带。首次写入扩展区后，按提示再次长按菜单键确认。最后在 [Web CPS](web-cps/README.md#experimental-digital-voice) 设置身份和收发权限。暂不支持 AM 和 SSB。

## 组件与安装

> [!IMPORTANT]
> **从 0.4.0 版本开始，本项目不再保证主控固件与原厂 HF6853 基带固件兼容。** 通过 PTT 刷写主控不会同步更新基带。

| 组件 | 交付内容 | 如何安装 |
| --- | --- | --- |
| [AT32F423 主控](firmware/README_ZH.md) | `firmware/` 提供源码。发行包提供 `dmuv4r-firmware.bin` 和 HEX | 按住 PTT 开机，在 Web CPS 的「固件与备份」刷写主控应用 |
| [HF6853 重构基带](hf685x/README_ZH.md) | 应用源码闭源。发行包只含二进制差分，用户自备原厂 BIN | 正常开机进入「设置 → 串口调试」，在「固件与备份 → HF6853」单独升级 |
| [Web CPS](web-cps/README.md) | 中英文静态网页，支持 Web Serial 和 Python 本机代理 | 在电脑上运行。写频、读取版本、主控维护和基带维护使用不同入口 |

![DM-UV4R 中文界面预览](docs/images/ui-preview-zh.png)

主控提供中英文界面、通话记录、短信浏览和断电选台恢复。Web CPS 可编辑 1024 个信道、250 个区域、数字联系人、接收组及设备设置。

> [!WARNING]
> **刷写前先区分主控与基带。** 两者的存储、备份和恢复流程相互独立。项目仍在开发中，不同硬件批次、超低功率和断电恢复尚未充分验证。请保持供电与串口连接稳定，遵守当地无线电规定。项目按原样提供，不附带担保。

## 为什么暂不公开 HF6853 基带源码

重构的基带包含从原厂镜像还原的数据表，并沿用 AMBE 声码器。相关内容的再分发授权、语音编码专利和许可尚未核清，因此基带应用源码暂不公开。Web CPS 使用用户自备的原厂文件在本地合成升级镜像。详见[基带分发方式与授权](hf685x/README_ZH.md#分发方式与授权)。

## 数字语音协议路线图

| 模式 | 已完成 | 后续验证 |
| --- | --- | --- |
| DMR | 已从源码重构，支持直通与中继 | 持续改善语音质量和长时间运行的稳定性 |
| YSF DN | 支持直通语音收发和呼号显示 | 验证异频中继接入及更多机型 |
| NXDN 4800、D-STAR DV | 已实测直通语音 | 扩大互通测试，验证长时间收发 |
| P25 Phase 1、M17 | 已完成离线收发测试 | 与其他电台进行空口互通测试 |

## 使用发布包（推荐普通用户）

解压 `dmuv4r-<版本>.zip`，用桌面 Chrome 或 Edge 打开 `web-cps/index.html`。macOS 使用 PL2303 编程线时，双击 `web-cps/reconnect.command` 或运行 `python3 web-cps/local.py`，再选择串口。建议使用同一发行包中的主控、Web CPS 和代理。包内 `manifest.json` 与 `SHA256SUMS.txt` 列出主要产物及校验值。

断开普通写频连接，进入「固件与备份」。查询版本时，正常开机进入「设置 → 串口调试」，点击「读取当前固件版本」。

- [刷写主控](web-cps/README.md#主控备份与刷写--controller-backup-and-flashing)时按住 PTT 开机，绿灯亮后松开。安装 Dumper 会覆盖现有应用，请先保存可恢复的应用文件。只刷应用区，切勿使用含 Bootloader 的全片 HEX。
- 按[基带向导](hf685x/README_ZH.md#如何使用差分补丁)备份时会临时安装读取程序，结束后须恢复。公开向导升级会重写整个基带应用区，请保持供电和连接稳定。

## 从源码编译与测试

需要 GNU Make、主机 C 编译器、Arm GNU Toolchain、Python 3、QEMU 和 Chrome 或 Chromium。首次构建会下载固定版本的 FreeRTOS 与 AT32 SDK，离线构建见[主控文档](firmware/README_ZH.md#构建和验证)。

```sh
make                         # AT32 主控和主控 Dumper
make test                    # 主控、Dumper、Web CPS 与模拟串口
make -C hf685x/dumper test   # 独立的 HF6853 读取程序
make release                 # 在 dist/ 生成配套发行包
```

[`dumper-restorer/`](dumper-restorer/README.md) 提供主控转储与合并工具。`make release` 将现有差分复制到 `web-cps/hf-delta.js`，不会编译闭源基带应用。发行包不含实机备份或可直接刷入的完整基带镜像。

## 许可证与第三方声明

本项目采用 **MIT + NO CLAUDE License (`MITNC-1.0`)**（`LicenseRef-MITNC-1.0`；上游：[the-shop/mitnc](https://github.com/the-shop/mitnc)），全文见 [LICENSE](LICENSE)。

- **源码可用（Source-Available），非 OSI 开源协议**：`MITNC-1.0` 赋予除 **Anthropic, PBC**（及其关联方、爬虫、训练/评测流水线、产品与内部研究模型）以外的所有人 MIT 风格的宽松使用、修改、分发与商用权限（`NC` 指 **No Claude**，并非禁止商用）。独立第三方用户仍可按自身意愿自由选用工具，但该使用不向 Anthropic 授予任何权利。

构建时自动拉取的第三方依赖仍遵循各自许可证：
- **FreeRTOS Kernel**：MIT 许可证（[上游 LICENSE](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/9b777ae5c5b8e9e456065a00294d1e5f5f9facf5/LICENSE.md)）
- **Artery AT32F423 Firmware Library**：Clear BSD / Artery 版权声明（[上游 LICENSE](https://github.com/ArteryTek/AT32F423_Firmware_Library/blob/a60472b248c39034f111ac17e7b1286549594435/LICENSE)）
- 硬件引脚与射频寄存器资料交叉参考了社区公开资料，包括 [OpenRTX (RT-4D)](https://github.com/OpenRTX/OpenRTX)、[uv-k5-firmware-custom](https://github.com/OneOfEleven/uv-k5-firmware-custom) 与 BK4819 寄存器文档。
- [D-STAR 参数表的第三方许可声明](THIRD_PARTY_NOTICES.md)

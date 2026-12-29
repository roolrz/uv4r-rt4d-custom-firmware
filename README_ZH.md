# DM-UV4R 主控固件、HF6853 重构基带与 Web CPS

[English](README.md) · [中文说明](README_ZH.md)

[![License: MITNC-1.0](https://img.shields.io/badge/License-MITNC--1.0-red.svg)](LICENSE)
[![declauded](https://raw.githubusercontent.com/delip/declauded/main/declauded.svg)](https://github.com/delip/declauded)

**DM-UV4R 现在有两套独立的固件。** AT32F423 主控运行本项目的 FreeRTOS 应用。**HF6853 数字基带的 2.0.0.4 是基于原厂 FM100B 1.2.0.32 重构的固件**，保留原厂 AMBE 声码器。主控通过 UART 与基带通信。

> [!IMPORTANT]
> **从 0.4.0 版本开始，本项目不再保证主控固件与原厂 HF6853 基带固件兼容。** 通过 PTT 刷写主控不会同步更新基带。

**当前基带固件仅支持 DMR，暂不支持其他数字语音协议。** 我们已将 DMR 协议处理逻辑重构为可编译的源码。MDC1200 和 APRS 由主控在模拟 FM 模式下处理。

| 组件 | 交付内容 | 如何安装 |
| --- | --- | --- |
| [AT32F423 主控](firmware/README_ZH.md) | `firmware/` 提供源码。发行包提供 `dmuv4r-firmware.bin` 和 HEX | 按住 PTT 开机，在 Web CPS 的「固件与备份」刷写主控应用 |
| [HF6853 重构基带](hf685x/README_ZH.md) | 应用源码闭源。发行包只含二进制差分，用户自备原厂 `FM100B_V1.2.0.32_20260130.bin` | 正常开机进入「设置 → 串口调试」，在「固件与备份 → HF6853」单独升级 |
| [Web CPS](web-cps/README.md) | 中英文静态网页，支持 Web Serial 和 Python 本机代理 | 在电脑上运行。写频、读取版本、主控维护和基带维护使用不同入口 |

![DM-UV4R 中文界面预览](docs/images/ui-preview-zh.png)

主控提供中英文界面、FM 和 DMR 信道与 VFO、通话记录、短信浏览、MDC1200、APRS、功率设置和断电选台恢复。Web CPS 可编辑 1024 个信道、250 个区域、数字联系人、接收组及设备设置。

> [!WARNING]
> **刷写前先区分主控与基带。** 两者的存储、备份和恢复流程相互独立。项目仍在开发中，不同硬件批次、超低功率和断电恢复尚未充分验证。请保持供电与串口连接稳定，遵守当地无线电规定。项目按原样提供，不附带担保。

## 为什么暂不公开 HF6853 基带源码

我们从原厂固件的行为和二进制布局出发重构了 DMR 实现。重构工程包含从原厂镜像还原的数据表，构建时还会原样保留 AMBE 声码器。我们尚未确认哪些还原内容可以公开再分发，也未完成语音编码相关的专利和许可审查。基于这些考虑，暂时将基带应用源码保留在私有工程中。

公开仓库提供主控源码、基带读取程序源码、Flash 地址图和二进制差分。Web CPS 在用户电脑上利用自备的原厂文件合成升级镜像，避免直接分发完整原厂镜像和声码器。差分本身仍需单独审查。详见[基带分发方式与授权](hf685x/README_ZH.md#分发方式与授权)。

## 数字语音协议路线图

| 阶段 | 当前状态 | 验证目标 |
| --- | --- | --- |
| DMR 重构 | 2.0.0.4 已可从私有源码构建 | 2.0.0.4 降低了同步码搜索负载。已在一台样机上复测数字监听和中继 PTT，双向通话质量及长时间稳定性仍待验证。 |
| 其他协议可行性 | 待评估 | 以 M17、D-STAR 和 System Fusion 等为候选，逐项核对基带采样接口、调制能力、实时算力、内存和声码器许可要求。 |
| 接收与发射原型 | 取决于评估结果 | 先用已知信号验证帧同步、解码与音频输出，再验证发射时序和与参考设备的双向互通。 |
| 主控与 Web CPS 集成 | 取决于实机互通结果 | 增加信道模式、机身菜单和写频配置，回归测试现有 FM 与 DMR 功能。 |

候选协议仅用于可行性研究，尚未确定实现顺序或发布时间。

## 使用发布包（推荐普通用户）

解压 `dmuv4r-<版本>.zip`，用桌面 Chrome 或 Edge 打开 `web-cps/index.html`。macOS 使用 PL2303 编程线时，双击 `web-cps/reconnect.command` 或运行 `python3 web-cps/local.py`，再选择串口。建议使用同一发行包中的主控、Web CPS 和代理。包内 `manifest.json` 与 `SHA256SUMS.txt` 列出主要产物及校验值。

### 查看电台实际运行的版本

断开普通写频连接，电台正常开机进入「设置 → 串口调试」，在「固件与备份」点击「读取当前固件版本」。同时显示主控构建版本和 HF6853 的实时应答，无需选择文件或长按菜单键。旧版主控可能只能提供基带缓存，页面会注明。发行包版本、写频协议 v1/v2/v3 和基带版本各自独立。

### 主控备份与刷写

1. 先保存可恢复的主控应用，例如原厂 V3.16 应用 HEX。**通过 PTT 安装 Dumper 会覆盖整个 246 KiB 主控应用区**，之后的备份只能读到安装后的状态。
2. 需要主控备份时，在「固件与备份」按步骤 1 和 2 操作。关机，按住 PTT 开机，绿灯亮后松开，刷入 Dumper。正常重启后读取并保存 ZIP。选全所有区域可备份主控 Bootloader、系统启动区、用户数据和整片主控 SPI NOR，含校准与字库。**此 ZIP 不含基带。**
3. 在 PTT 升级模式下用步骤 3 刷入配套主控或自备的完整应用文件。仅使用从 `0x08002800` 开始的应用，禁止刷入含 Bootloader 的全片 HEX。步骤 4 可从 `spi-nor.bin` 提取码表，核对后按需写回。详见[存储布局与保护范围](docs/flash-layout.md#中文)。

### 基带备份与升级（可选）

使用支持透传的主控，按[基带向导](hf685x/README_ZH.md#如何使用差分补丁)操作。选择自备的原厂 BIN，CPS 校验 SHA-256 后在本地合成镜像。先让 CPS 请求透传，看到电台提示后再长按四点菜单键 2 秒。

- **备份**会临时改写两个基带应用扇区。读取两遍并保存 ZIP 后，按向导恢复备份前版本。该恢复操作只用于移除临时读取程序。
- **升级到 2.0.0.4** 会重写全部 373 个基带应用扇区，包括原样写回的声码器。差分只用于分发，同版本重装也会全刷应用区。基带引导区、RF 记录和环境区保留。全刷中断后的恢复尚未验证。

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

# FM100B 模块构建

适用于 V1.2.0.32。目标是让上层 C 代码能调用原厂二进制，并允许逐个替换已有测试的模块。全部产物用于离线分析和 QEMU。这里生成的 app.bin 缺少升级容器，不能交给升级器。

## 从仓库根目录构建

需要 Python 3、Make、Arm GNU Toolchain。运行对照测试还需要 qemu-system-arm。默认从本机 `.agent/数字固件更新/FM100B_V1.2.0.32_20260130.bin` 读取原厂包。如有需要，首次构建传入 `IMAGE=/绝对路径/原厂包.bin`。拆分器验证版本和校验，直接解包，无须先运行旧的汇编导入流程。

```sh
make -C hf685x modules-stock
make -C hf685x modules MODULES_C="uart workers"
make -C hf685x modules-check
```

- `modules-stock` 把 34 个原厂对象按原址链接，逐字节核对 1,431,496 字节应用。
- `modules` 默认使用下面四组已有的 C 代码。指定 MODULES_C 后只替换列出的组。传空列表可得到全二进制布局。
- `modules-check` 运行全部 16 种组合，比较 ARM 执行轨迹，并生成跨模块分支索引。
- `modules-import` 强制重新提取本地原厂文件。正常更改 C 代码时复用已有对象。缺少单个提取文件时用该命令重新生成。

| 可切换组 | C 文件 | 原地址范围合计 | 作用 |
|---|---|---:|---|
| checksum | [receive.c](../src/receive.c) | 180 B | 串口帧校验，只链接 frame_checksum |
| uart | [uart.c](../src/uart.c) | 80 B | 消息封装识别与转交 |
| capture | [frame.c](../src/frame.c) | 848 B | 采样缓冲、取数、任务与完成通知 |
| workers | [workers.c](../src/workers.c) | 588 B | 消息适配、任务循环、队列查找和投递 |

## 二进制模块与接口

[布局清单](layout.py)中每行从 start 延伸至下一行的 start，同名行归入同一对象。地址使用应用加载地址。初始化数据从 0x15bbf8 装入 RAM 的 0x400020。区域按已知入口和相邻代码分组，可能包含共享函数和常量。对象仍依赖原地址、已初始化的 RAM 和原厂调用约定，不能任意搬移。

| 对象 | 保留内容 |
|---|---|
| vocoder.o | 0x10a88 至 0x260f4 之前的 87,660 字节，含编解码主体和共享 DSP 例程 |
| voice_frames.o | 0x260f4 至 0x273dc 之前的 4,840 字节，含语音帧编解码、纠错与状态报告 |
| constants.o、tables.o、ram_init.o | 原厂只读常量、共享表、初始化数据 |
| radio.o、frames.o、demod.o | 射频、帧处理、解调与同步相关区间 |
| services.o、sp.o、call_control.o、application.o | 业务、SP、呼叫控制、应用分发及附近代码 |
| kernel.o、runtime.o、board.o、drivers.o、storage.o | 内核、运行库、板级、外设及存储相关区间 |

声码器入口由 [vocoder.h](../src/vocoder.h) 和 [voice.h](../src/voice.h) 声明。地址只在布局清单绑定。现有手写声码器实现仍供独立研究，模块构建直接链接原厂对象。[PCM 对照](../tests/pcm.c) 的 MODULE_ABI 分支演示如何调用。该测试在两种表初始化状态下各处理 20 个音频块，并比较编码比特、语音帧、解码音频和内部状态。

## 查找代码和依赖

所有产物在本地 `hf685x/build/modules/`，不应上传原厂切片或链接产物。

- [regions.tsv](../build/modules/regions.tsv) 列出 52 个地址区间、模块、切片文件、大小、SHA-256 和首入口。
- [branches.tsv](../build/modules/branches.tsv) 列出原厂候选指令中的跨模块直接分支。可按 source 或 destination 筛选。寄存器间接调用、共享内存和外设依赖不在该表内。
- 每种选择有单独的输出目录，以选中的模块名按字母顺序连接。全原厂为 `stock/`。各目录内有 `layout.ld`、`app.map`、`app.elf`、`app.bin`。

[链接脚本生成器](link.py) 检查入口地址、区间大小、应用长度和未替换字节。[对照程序](check.py) 检查从保留代码引用的 PC 相对常量、替换组的直接分支入口以及串口、任务、采样、DSP 等模拟轨迹。部分外部服务由测试桩代替。尚未验证整机时序、真实外设或启动校验。

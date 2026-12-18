# FM100B V1.2.0.32 固件重建

工程提供基线、实验镜像和[本机 C 模型](lift.md)。基线用于核对原厂文件，实验版用于逐段迁移到 C。当前可以从本地导入后的源码树编译出相同的应用及完整升级包。大部分代码仍然是机器生成的 ARM 汇编，常量表、语音算法和未分类的字仍依赖原厂数据。没有取得厂商 C 工程、Bootloader 或编译器配置。

## 使用

需要 Python 3、Make、Arm GNU Toolchain、QEMU、主机 C11 编译器、ar 和 cmp。已测试 arm-none-eabi-gcc 16.2.1。包名、SHA-256 和设备边界见 [模块分析](image.md)。从项目根目录执行。

```sh
# 只在首次导入时执行。已有 build/local 时跳过。
make -C hf685x import

# 日常重建，无须再次读取原厂 BIN。
make -C hf685x all

# 与原始包逐字节比较，运行校验、C 差分及研究版测试。
make -C hf685x check

# 在临时目录重新导入并从两棵独立源码树构建，验证不依赖旧产物。
make -C hf685x reproduce
```

原厂 BIN 默认位于 `hf685x/vendor/FM100B_V1.2.0.32_20260130.bin`。另存时给 `import`、`verify`、`check`、`reproduce` 传 `IMAGE=/绝对路径/文件.bin`。仅运行 `make -C hf685x research` 不需要原厂包，前提是已完成导入。

| 本地路径，相对于 hf685x | 用途 |
|---|---|
| `build/c-only/` | 独立主机 C 工程，使用 `make standalone` 生成 |
| `build/local/image.S` | 汇编入口，引用手写启动代码和本地恢复的分段汇编 |
| `build/local/prefix.hex` | RBL 的 76 个元数据字节，不含校验和长度 |
| `build/fm100.elf`、`build/fm100.map` | 原地址链接的基线与映射 |
| `build/app.bin` | 基线应用 1,431,496 字节 |
| `build/FM100B-reproduced.bin` | 完整基线升级包 1,527,808 字节 |
| `build/research.elf`、`build/research.map` | 混合 C 和汇编的实验版，仅供离线仿真 |
| `build/differential.elf` | 在 ARM926 模型上调用待测入口的测试程序 |

`build/` 整体由 Git 忽略，包含厂商派生内容。不要把长期开发的修改仅留在该目录。直接修改 `src/` 下的手写实现或生成规则，避免误删导入结果和将厂商代码提交到仓库。导入拒绝覆盖已有树。

## 基线如何得到

1. [recover.py](../tools/recover.py) 限定原厂 SHA-256，检查块 CRC、头部和正文后，使用 GNU objdump 解释 ARM 指令。以已知入口、直接调用、函数序言和候选指针为起点遍历分支。对已确认的 UART 分发表使用符号引用。对不能确认的字保留原值，不推测数据类型。
2. [reset.S](../src/reset.S) 管理异常向量、处理器模式栈、寄存器初始化、初值搬运和 BSS 清零。[layout.S](../src/layout.S) 保持启动常量池地址。[链接脚本](../src/fm100.ld) 和 [RAM 布局](../src/memory.ld) 分离装载地址和运行地址。
3. 导入时试汇编并逐字比较，工具链无法等值编码的候选可回退为 `.inst`。本次产生 161,295 条候选助记符，没有候选用到该回退。仍有大量 `.word`。这项统计不能用作功能还原率。分段文件名是导航提示，部分文件包含多个子系统。PC 相对偏移和未符号化的指针仍要求固定地址。
4. 后续 `make all` 只运行汇编、链接、objcopy 和 [rebuild.py](../tools/rebuild.py)。不使用整包复制或 `.incbin`。从应用和元数据重新计算长度、FNV-1a、CRC32、每条记录的 CRC16 和填充。仅在完整包 SHA-256 命中已知原厂值且反向解析通过时生成基线包。比较用的 `verify` 单独读取原始 BIN。

## C 迁移范围

[port.py](../tools/port.py) 按已验证的边界移除 64 段本地汇编。[port.ld](../src/port.ld) 固定入口和后续代码地址，链接器检查重叠。[probe.py](../tools/probe.py) 比对 ELF 导出的所有其余字节，任一变化即失败。0x26C10 的 8 字节 voice_enabled 和 0x9DC68 的 32 字节 env_read 编译后与原版相同。另用 nm 检查这两个符号的类型、地址和长度。还校验了区间外代码通过 PC 相对加载读取的共享字面量。区间采用 ARM 地址，右端不含。

| 区间 | C 代码及约束 |
|---|---|
| `0x105E8–0x10870` | [receive.c](../src/receive.c) 的 FIR、块处理和中心估计。原来的两个专用 FIR 由 C 循环替代，17 个系数右移 15 位，65 个系数右移 14 位。两个内部入口不保留独立 ABI，已知调用仅来自一起替换的滤波函数 |
| `0x10A88–0x11384`、`0x11A9C–0x11CB8` | [codec.c](../src/codec.c) 的半帧分析、编解码入口、状态初始化、报告和控制。[profile.c](../src/profile.c) 管理参数位宽 |
| `0x16CD4–0x16D4C`、`0x23F90–0x24420` | [fft.c](../src/fft.c) 的定点归一化、复数能量、置换、蝶形和指数调整 |
| `0x1D41C–0x1D5BC` | [conditioning.c](../src/conditioning.c) 的输入滤波和饱和舍入 |
| `0x15840–0x15D38`、`0x15F3C–0x15FE8`、`0x16730–0x167D0`、`0x16F54–0x17064` | [fixed.c](../src/fixed.c) 的定点加减乘除、平方根近似、比较、查表与插值、复制和填充。0x15AC0 保留原有 0x7FFF 常量 |
| `0x255E4–0x25650`、`0x260F4–0x26B90`、`0x26C10–0x273DC` | [voice.c](../src/voice.c) 的位流转换、72 位信道编解码、纠错、软判决候选、交织与质量统计，共 10 段。保留中间 128 字节常量 |
| `0x276E8–0x277D4` | [fft.c](../src/fft.c) 中 17 字节的运行时表更新。调用方的 8 字节比较保持不变 |
| `0x27B20–0x27B98` | [startup_data.c](../src/startup_data.c) 读取两处各 8 字节的启动数据 |
| `0x29614–0x29734`、`0x29B40–0x29D3C` | [message.c](../src/message.c) 的信道选择、监听、信道模式与省电消息 |
| `0x2D39C–0x2D3FC`、`0x3071C–0x307D4` | [message.c](../src/message.c) 将 13 个无载荷命令和 17 个带载荷命令转换成内部消息 |
| `0x33750–0x33804` | UART 大端反码和，处理奇数字节及循环进位 |
| `0x3E55C–0x3E5C0` | [frame.c](../src/frame.c) 的双槽接收完成分派 |
| `0x3E71C–0x3E840`、`0x3E840–0x3E904`、`0x3E904–0x3EA08` | [frame.c](../src/frame.c) 的双缓冲生产者、消费者和接收任务 |
| `0x3EC44–0x3ED04`、`0x3EF78–0x3EFFC`、`0x3F098–0x3F0E0`、`0x3F1C8–0x3F2EC` | [startup_data.c](../src/startup_data.c) 的候选页扫描、失败消息、读取 os_key 及启动分派 |
| `0x3F5C0–0x3F648` | [workers.c](../src/workers.c) 的四个消息适配入口 |
| `0x3F648–0x3F698` | [uart.c](../src/uart.c) 分辨两种消息格式并计算长度 |
| `0x3F698–0x3F7E4` | [audio.c](../src/audio.c) 的样点均值、去直流和 8 个 2880 字节缓冲区的重置、申请、归还。有效输入要求样点数量为正。池对象的步长为 2882 字节 |
| `0x40364–0x403D8`、`0x4CAB8–0x4D0D0` | [stream.c](../src/stream.c) 的标准帧投递、回调注册、重置、关闭请求和双格式组帧，共 5 段 |
| `0x4D0D0–0x4D320` | [serial.c](../src/serial.c) 的串口收发、任务与事件接口 |
| `0x5079C–0x50950` | [abi.c](../src/abi.c) 绑定滤波历史、状态、系数和环形缓冲，区间余量放置相位评分函数 |
| `0x52AC8–0x52EEC` | 同步搜索、极性与相位选择。上一候选的有符号相关值进入下一候选的直流累加。直接重置会导致部分相位结果相差一个样点 |
| `0x7E9C4–0x7EB88`、`0x7EB88–0x7F0A0` | [workers.c](../src/workers.c) 和 [services.c](../src/services.c) 的工作线程、消息路由和启动分支 |
| `0x9C2EC–0x9C32C`、`0x9C32C–0x9C3B4`、`0x9C3B4–0x9C400`、`0x9C41C–0x9C514`、`0x9C514–0x9C57C`、`0x9C614–0x9C74C`、`0x9C870–0x9C980` | [environment.c](../src/environment.c) 的状态、缓存、记录扫描与按键名查找配置 |
| `0x9CAA8–0x9CC1C`、`0x9CC1C–0x9CE90`、`0x9D314–0x9D3D0`、`0x9D794–0x9D83C`、`0x9DBF8–0x9DC30`、`0x9DC68–0x9DC88` | [environment.c](../src/environment.c) 的记录与扇区解析、遍历、配置读取、CRC32 和读接口 |
| `0xA848C–0xA86A0` | [partitions.c](../src/partitions.c) 的设备查询、分区表反向搜索和缓存 |
| `0xAA1C4–0xAA524` | [ring.c](../src/ring.c) 的已用长度、普通写入、覆盖写入和取出 |

C 独立参考实现由 DMR 同步字生成分组，实验 ELF 则读取模块 RAM 符号表。要求符号表为平衡的正负序列，原相位索引与符号表一致。FIR 仍读取原镜像内的系数。地址表和未识别的间接调用仍是移植风险。

## 验收和限制

- 两次隔离构建均与原始升级包逐字节相同，SHA-256 为 `f8f84eaf8779fad28914204d75732bb48390aec57679a91f61129420d75d7c01`。
- [差分测试](../tests/differential.c) 向 RAM 填入非零哨兵后调用启动搬运和清零函数，逐字检查。覆盖 0 到 1024 字节的帧校验、4096 组同步、128 批共 30,720 个滤波样点、240 种音频长度，以及缓冲池耗尽、无效地址和重新分配。未执行完整复位或空指针日志路径。
- DSP 测试包括 16,384 组定点输入、65,536 个插值输入、600 组复制填充和 2,048 组向量。向量运算通过 [vector.ld](../src/vector.ld) 在临时 QEMU 组合副本中重定向。
- [基带测试](baseband.md) 比较两版同步矩阵、模拟 RAM 换表实验和 76,800 个输出样点，结果完全一致。此处比较两套实现的输出，和带噪信号相对于发送符号的错判率是不同指标。
- 尚未替换整个 RTOS、声码器、信道控制和射频外设代码。QEMU 直接调用入口，不能证明真实硬件时序、栈峰值、功耗、开机或通话等价。实验 ELF 不生成升级包。没有向实机写入数据。

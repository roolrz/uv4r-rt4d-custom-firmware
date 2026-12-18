# HF685x 数字模块 / HF685x Digital Module (WIP Research)

> **Disclaimer / 免责声明**
>
> 本子工程尚处于开发与研究阶段，仅用于互操作性分析、模块化重建研究与离线 QEMU 仿真。仓库**不包含**任何原厂固件、声码器二进制或反汇编输出。构建产物**严禁直接刷入实机**——模块引导程序未随原厂升级包提供，启动校验与故障恢复机制尚未确认，盲目刷写可能导致数字模块永久变砖。
>
> This subproject is an **incomplete work-in-progress** intended strictly for interoperability research and offline QEMU simulation. No proprietary vendor firmware, vocoder binaries, or disassemblies are included. **Never flash any build output from this directory to a physical radio**—the module bootloader is unavailable and recovery is unverified.

本工程用于离线研究 DM-UV4R 配套的 FM100B V1.2.0.32。应用按原地址拆成 34 个对象。声码器、共享表和未替换的代码沿用本地原厂二进制。采样、任务队列、串口接收和帧校验可单独切换为 C 实现。

## 从模块构建开始

运行 `make -C hf685x help` 可查看常用目标，`make -C hf685x test` 可在没有原厂文件的情况下测试容器和模块边界。

需要 Python 3、Make、Arm GNU Toolchain，运行对照测试另需 QEMU。将自行合法获取的原厂包放在 `hf685x/vendor/FM100B_V1.2.0.32_20260130.bin`（该目录由 Git 忽略），也可在首次构建时指定 `IMAGE=/绝对路径/FM100B_V1.2.0.32_20260130.bin`。从仓库根目录运行下列命令。

```sh
# 重组原厂应用，核对全部字节
make -C hf685x modules-stock

# 只用 C 替换串口接收和任务队列
make -C hf685x modules MODULES_C="uart workers"

# 验证 16 种组合和声码器 C 接口
make -C hf685x modules-check
```

[模块构建说明](modules/README.md)列出了地址、接口、依赖和测试范围。构建结果放在 `hf685x/build/modules/`。**这里的 app.bin 仅供分析和仿真，不能直接刷入。** 模块引导程序未随升级包提供，启动校验和故障恢复仍待确认。详见[原厂文件与升级边界](docs/image.md)。

## 代码导航

| 目录 | 内容 |
|---|---|
| [modules/](modules/) | 原厂切片、地址布局、混合链接及组合验证 |
| [src/](src/) | ARM 入口、硬件适配、DSP 和[声码器接口](src/vocoder.h) |
| [src/at/](src/at/) | AT 命令、请求、事件和通知 |
| [src/session/](src/session/) | 信道、呼叫、扫描、提示音及设置 |
| [src/tasks/](src/tasks/) | 消息路由、CCL、APP、MSGPROC、定时器及外设控制模型 |
| [src/nv/](src/nv/) 和 [src/kernel/](src/kernel/) | 非易失存储和 RTOS |
| [tools/](tools/) 和 [lift/](lift/) | 固件容器、分析索引、QEMU 工具及寄存器级 C 转换 |
| [mk/](mk/) 和 [tests/](tests/) | 分组构建规则及测试程序 |
| [experiments/](experiments/) | [M17 离线实验](docs/baseband.md)，通过单独的 m17 目标启用 |

## 深入分析

[完整升级包重建](docs/reproduction.md)使用单独的本地汇编导入流程。首次运行 `make -C hf685x import`，再使用下列目标。原厂文件和生成的二进制、汇编及常量表仅保留在本地。

| Make 目标 | 用途 |
|---|---|
| `verify` | 按字节对照重新生成的完整升级包 |
| `business` | 生成[业务索引](build/business.tsv)、[SP 入口](build/sp-handlers.tsv)和[下游服务](build/service-boundaries.tsv)，见[业务对照说明](docs/business.md) |
| `standalone` | 生成并测试[独立主机 C 工程](docs/lift.md) |
| `check` | 运行基线、指令、内核和业务回归，详见[应用拆解](docs/application.md)和[内核记录](docs/kernel.md) |
| `reproduce` | 在两个临时目录重建并对比原包和生成源码 |

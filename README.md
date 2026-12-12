# DM‑UV4R 固件工程

面向 DM‑UV4R 的 FreeRTOS 固件，提供模拟 FM、DMR 和面板操作。

- 应用固件、串口调试和 PTT 升级工具。 [firmware](firmware/)
- 转储固件、备份和恢复工具。 [dumper-restorer](dumper-restorer/)
- 网页写频工程，尚未实现。 [web-cps](web-cps/)
- HF685x 数字模块固件重建、校验和基带实验。 [hf685x](hf685x/)

安装 Arm GNU Toolchain、Make、Python 和 QEMU 后，从仓库根目录运行。

```sh
make -C firmware all test qemu-smoke
make -C dumper-restorer test
```

原厂镜像、实机备份和含原厂资源的升级包保存在本地。打包和刷写说明见 [固件 README](firmware/README.md#ptt-打包和烧录)。

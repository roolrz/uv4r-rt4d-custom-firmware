# DM-UV4R AT32 主控与 SPI NOR 备份及恢复

**本工具只备份主控侧。** HF6853 有独立的基带 NOR，原厂 1.2.0.32 和重构版 2.0.0.0、2.0.0.4 的备份请使用 [Web CPS 基带向导](../hf685x/README_ZH.md#如何使用差分补丁)。两个 ZIP 的用途见[存储布局](../docs/flash-layout.md#中文)。

**The controller Dumper excludes the HF6853 NOR.** Use the [separate baseband wizard](../hf685x/README.md#applying-a-binary-patch) for factory 1.2.0.32 or reconstructed 2.0.0.0 and 2.0.0.4. Installing the controller Dumper via PTT replaces the entire controller application before capture.

以下编译和合并命令在源码工程中执行。`src/` 放转储固件，`tools/` 放主机备份、镜像解析和合并代码，`tests/` 放协议和 QEMU 测试。根目录的 `backup.py` 指向主机工具入口。

独立应用从 `0x08002800` 启动，向量表使用与 V3.16 原厂应用相同的长度和初始栈地址。链接器限制占用一个 2 KiB 扇区，完整扇区在 V3.16 原厂 HEX 覆盖范围内。USART6 使用原写频口，115200、8N1。完成上电初始化后 PA14 绿色 LED 短闪，读到数据时约每半秒闪一次，停止收到读请求约一秒后熄灭并恢复 SWCLK。 [板级引脚](https://github.com/OpenRTX/OpenRTX/blob/34052ea7119339641ce64429cc3cf2626302a12a/platform/targets/RT-4D/pinmap.h) · [AT32F423 Flash 扇区表](https://www.arterychip.com/download/RM/RM_AT32F423_EN_V2.03.pdf#page=77)

| 文件 | 内容 |
| --- | --- |
| `mcu-flash.bin` | 从 `0x08000000` 读取主控片内 Flash，含机器的前 10 KiB Bootloader 和应用区。安装转储固件前已擦写的字节会反映为安装后的状态。 |
| `spi-nor.bin` | 外置 SPI NOR 的整片字节，容量来自 JEDEC ID。含校准、码表、联系人、短信、字库和语音资源。大于 16 MiB 使用专用四字节读命令。 |
| `at32-boot-memory.bin` | 芯片自己映射的 20 KiB 启动存储器 `0x1FFFA400–0x1FFFF3FF`。 |
| `at32-user-data.bin` | `0x1FFFF800–0x1FFFF9FF` 的 512 字节用户系统数据。 |
| `backup.json` | 设备 UID、JEDEC ID、各区长度、完成文件的 SHA‑256 和读取错误。 |

只发送读取请求。Cortex‑M4 执行某条读取指令时若产生访问故障，该块返回错误，工具继续尝试其它区域。转储范围限于主控可读的地址与板上 SPI NOR。 [AT32F423 内存布局](https://www.arterychip.com/download/RM/RM_AT32F423_EN_V2.03.pdf#page=77) · [Winbond 四字节读命令](https://docs.rs-online.com/b158/0900766b81703fb8.pdf#page=39)

> **安装和读取的范围不同。** 读取程序运行时只读。Web CPS 通过 PTT 安装时会擦写全部 246 KiB 主控应用区，即使 Dumper 本身只占一个扇区。安装前请另存完整主控应用，安装后的 `mcu-flash.bin` 无法恢复被覆盖的原内容。

## 编译和读取

从仓库根目录运行。SDK 默认使用 FreeRTOS 项目已下载的 AT32 依赖，也可通过 `AT32=/path/to/AT32F423_Firmware_Library` 指定。

```sh
make -C dumper-restorer
make -C dumper-restorer test
```

使用调试器安装时，将 `dumper-restorer/build/dmuv4r-dumper.hex` 的擦写限定到 `0x08002800–0x08002FFF`。进入转储固件后，用实际写频串口读出数据。`--resume` 用同一个输出目录和同一台设备继续中断的读取。每个 1 KiB 块校验 CRC‑32，完成后保存文件哈希。

```sh
python3 -B dumper-restorer/tools/backup.py read --port /dev/cu.PL2303-USBtoUART2010 --output dumper-restorer/radio-backup
```

115200 baud 转储 16 MiB 的理论传输时间约 25 分钟，32 MiB 约 50 分钟，外加命令和校验的时间。

## 在原厂正常模式先备份 SPI NOR

机器正常开机后可直接用原厂 CPS 的 `0x52` 读取外置 NOR。此路径只发送普通 CPS 会话开启和读块命令。`--mib` 填已确认的芯片容量，原厂每块回复不报告容量。中断后可加 `--resume`，工具会向同一台机器重新读取首尾已保存的块确认一致，再继续写文件。下例读取 16 MiB，完成后重启对讲机离开 CPS。

```sh
python3 -B dumper-restorer/tools/backup.py stock-spi --port /dev/cu.PL2303-USBtoUART2010 \
  --mib 16 --output dumper-restorer/radio-backup/spi-nor.bin
```

`stock-spi` 将 SHA-256 输出到终端，请随备份保存。该命令不会生成 `spi-nor.json`。若使用主控开发工具 `flash.py flash`，另见[本地刷机清单格式](../firmware/README_ZH.md#ptt-打包和烧录)。

## 用原厂 HEX 补回应用区

将自行取得的原厂 V3.16 映像放在 `factory/firmware.hex`，本机转储存入 `radio-backup/`。这两个目录由 Git 忽略。`restore-app.hex` 的覆盖范围取决于合并模式。`mcu-rebuilt.hex` 含 Bootloader，只用于归档。

只有安装时确实限制在上述一个扇区，才使用 `--method sector`。工具比对转储起始处的 dumper 字节和原厂 HEX 在其它应用地址的内容，匹配后仅补回该扇区。结果中的 `restore-app.hex` 只包含要还原的一个扇区，仅用于限定该扇区的调试器恢复，禁止交给 PTT 或 Web CPS 刷写。它可与供归档的全片 `mcu-rebuilt.bin` 和 `mcu-rebuilt.hex` 分开使用。原始转储文件留在输入目录。被覆盖扇区的原内容来自原厂 HEX，其它位置来自实机读取。

```sh
python3 -B dumper-restorer/tools/backup.py merge --raw dumper-restorer/radio-backup/mcu-flash.bin \
  --method sector --output dumper-restorer/radio-backup/rebuilt-sector
```

通过 Web CPS 或原厂 PTT 流程安装时，使用 `--method stock-updater`。`restore-app.hex` 的内容来自自备原厂应用 HEX。此模式将原厂 HEX 覆盖的部分与实机前 10 KiB 合并，结果标明 `0x08028758–0x0803FFFF` 的原有数据未知，不生成全片 BIN。需要完整备份时，安装前须保证这段尾部没有被擦写。

## 验证

`make test` 用同一份 C 协议代码模拟串流，核对块校验、断点续传和区域错误，并用生成的测试 HEX 核对两种合并范围。QEMU 运行实际启动与异常处理代码，确认访问故障后仍能读取其它地址。实机已通过 USART6 读取主控 Flash、芯片启动存储器和用户系统数据，并用四个 SPI NOR 读块核对了原厂 CPS 的整片镜像。启动时也观察到绿色 LED 短闪。

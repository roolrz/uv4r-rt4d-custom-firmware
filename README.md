# DM-UV4R Custom Firmware, Web CPS & Tools

[English](README.md) · [中文说明](README_ZH.md)

[![License: MITNC-1.0](https://img.shields.io/badge/License-MITNC--1.0-red.svg)](LICENSE)
[![declauded](https://raw.githubusercontent.com/delip/declauded/main/declauded.svg)](https://github.com/delip/declauded)

Source-available FreeRTOS firmware, browser-based Web CPS (with guided backup, firmware flashing, and restore), read-only Flash dumper, and offline HF685x digital module research for the **DM-UV4R** handheld transceiver (AT32F423 + BK4819 + HF6853 + 16 MiB SPI NOR).

![DM-UV4R Custom Firmware UI Preview (English)](docs/images/ui-preview-en.png)

*Pixel-exact 128×64 LCD renders (top: DMR channel standby with 11-bar S1–S9+20 S-meter & dBm RSSI, FM VFO standby, dedicated DMR incoming call view; bottom: icon carousel menu, DMR call target dialer, Display & keys / Language settings).*

> [!WARNING]
> **Work in Progress & Disclaimer — Read Before Flashing**
>
> - **Experimental status**: All four components in this repository are **under active development and not yet complete**. Features such as experimental DMR ultra-low power, some DMR/APRS edge cases, and multi-revision hardware compatibility still require broader real-hardware testing.
> - **Back up before flashing**: Flashing firmware carries inherent risk (power loss, unstable USB-serial cables, hardware revision differences). **Always back up your radio's SPI NOR (especially factory RF calibration at `0x000000–0x001FFF` and fonts at `0x164000–0x251FFF`) and Bootloader before flashing.** See [Flash Memory Layout & Protection Rules](docs/flash-layout.md).
> - **No warranty & RF compliance**: Licensed under **MITNC-1.0** (`LicenseRef-MITNC-1.0`, MIT + No Claude source-available license; `AS IS`, without warranty of any kind). You are solely responsible for complying with local amateur radio regulations regarding frequency bands, power limits, and digital/packet transmissions.
> - **No proprietary vendor files**: This repository contains **source code only** and distributes no vendor firmware, factory dumps, or vocoder binaries.
> - **Release bundles are version-matched**: Published release archives bundle the matching Web CPS (codeplug editor + dumper backup + firmware flasher/restorer) together with the pre-built custom firmware and dumper binaries from the same version. Cross-version compatibility between releases is not guaranteed.

## Repository Overview

| Directory | Description | Status |
| --- | --- | --- |
| [`firmware/`](firmware/) | Standalone FreeRTOS V11.3.0 application for AT32F423 (`0x08002800`), supporting analog FM, DMR via HF6853 (memory & VFO DMR), bilingual EN/ZH catalog i18n, 128×64 standard S-meter (11-bar S1–S9+20 + dBm RSSI) home screen with softkeys & dedicated RX/TX call view, icon carousel menu with numeric shortcuts, radio button settings and an FM signaling selector, power-off channel/language resume, 3-level/global power, hardware-verified 1200 baud Bell 202 APRS TX/RX (Mic-E decoding, Yaesu-style pop-up, Station List & Message List), MDC1200, cached DMR call log, DMR SMS browser, USART6 debug console, and PTT flashing tools. | Active WIP |
| [`web-cps/`](web-cps/) | Zero-dependency bilingual (EN/ZH) static HTML/CSS/JS Web CPS (Web Serial + optional Python local serial bridge `local.py`, protocol v1/v2/v3). Edits FM/DMR channels, zones (`Z1–Z250`), contacts, RX groups, device settings, MDC1200/APRS, and includes a guided **Firmware & Backup** workflow (flash Dumper → full backup ZIP → flash/restore firmware → safe codeplug restore from `spi-nor.bin`). | Active WIP |
| [`dumper-restorer/`](dumper-restorer/) | Read-only 2 KiB dumper (`0x08002800–0x08002FFF`) and Python backup/merge CLI for dumping MCU Flash (including the 10 KiB Bootloader), AT32 system boot memory, user option bytes, and external SPI NOR. | Functional |
| [`hf685x/`](hf685x/) | Offline modular reconstruction, C adapter verification, and M17 baseband experiments for the HF685x (FM100B V1.2.0.32) digital module. **Research & QEMU simulation only — DO NOT flash to a radio.** | Research WIP |
| [`docs/flash-layout.md`](docs/flash-layout.md) | Verified AT32F423 & SPI NOR memory map, mandatory read-only protection boundaries, and backup contents. | Reference |
| [`tools/release.py`](tools/release.py) | Builds the custom firmware + dumper and packages a self-contained, version-matched release archive with Web CPS. | Tooling |

## Using a Release Package (Recommended for End Users)

Each GitHub Release provides a version-matched archive (`dmuv4r-<version>.zip`) containing:
- `web-cps/` — Static Web CPS with the **matching pre-built custom firmware and dumper** pre-loaded and SHA-256 verified.
- `firmware/` & `dumper/` — Raw `.bin` and `.hex` binaries + `SHA256SUMS.txt`.
- `docs/flash-layout.md` & `LICENSE`.

Quick start:
1. Open `web-cps/index.html` in desktop Chrome/Edge — **or on macOS with a PL2303 cable, double-click `web-cps/reconnect.command` / run `python3 web-cps/local.py`** (required because Chrome Web Serial's `IOSSIOSPEED` ioctl wedges macOS's built-in PL2303 driver; `local.py` uses standard POSIX `termios` and auto-recovers PL2303).
2. Switch to the **固件与备份 (Firmware & Backup)** tab and read the disclaimer.
3. Follow the guided 3-step workflow:
   - **Step 1 (Flash Dumper)**: Power off → hold PTT and power on → release PTT when green LED lights → flash the bundled Dumper.
   - **Step 2 (Read Full Backup)**: Power cycle normally (no PTT) → verify green LED blinks briefly → connect Dumper and download the verified `.zip` backup (`backup.json`, `mcu-flash.bin`, `at32-boot-memory.bin`, `at32-user-data.bin`, `spi-nor.bin`).
   - **Step 3 (Flash / Restore Firmware)**: Enter PTT upgrade mode again → flash the bundled custom firmware, or select your own `.bin`/`.hex` (such as a stock V3.16 application `.hex` to restore stock firmware).

> [!IMPORTANT]
> Never flash a full-chip HEX starting at `0x08000000` (such as `mcu-rebuilt.hex`). The PTT flasher validates that application images start at `0x08002800`, fit within 246 KiB, and have a valid initial MSP below `0x2000C000`.

## Building & Testing from Source

Prerequisites: **Arm GNU Toolchain** (`arm-none-eabi-gcc`), **GNU Make**, **Python 3**, **QEMU** (`qemu-system-arm`), and **Chrome/Chromium** (for Web CPS browser tests).

```sh
# Build & test main MCU firmware (host unit tests + QEMU smoke & UI tests)
make -C firmware all test qemu-smoke

# Build & test read-only dumper
make -C dumper-restorer all test

# Run Web CPS local transport tests & headless browser tests
python3 -B -m unittest discover -s web-cps/tests -p 'test_*.py'
python3 -B web-cps/tests/run.py

# Run HF685x container & boundary unit tests (no vendor image required)
make -C hf685x test

# Build a complete version-matched release bundle in dist/
make release
```

The first `firmware` build fetches pinned commits of [FreeRTOS Kernel V11.3.0](https://github.com/FreeRTOS/FreeRTOS-Kernel) and [Artery AT32F423 Firmware Library](https://github.com/ArteryTek/AT32F423_Firmware_Library). For offline builds, pass `FREERTOS=/path/to/FreeRTOS-Kernel AT32=/path/to/AT32F423_Firmware_Library`.

## License & Third-Party Notices

This project is licensed under the **MIT + NO CLAUDE License (`MITNC-1.0`)** (`LicenseRef-MITNC-1.0`; upstream: [the-shop/mitnc](https://github.com/the-shop/mitnc)) — see [LICENSE](LICENSE).

- **Source-available, not OSI Open Source**: `MITNC-1.0` grants MIT-style permissive rights (including commercial use) to everyone **except Anthropic, PBC** and its affiliates, crawlers, training/evaluation pipelines, products, and internal research models (`NC` stands for **No Claude**, not non-commercial). Independent third-party users remain free to use their own chosen tools without granting Anthropic any rights.

Third-party components fetched at build time remain under their respective licenses:
- **FreeRTOS Kernel** — MIT License ([upstream LICENSE](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/9b777ae5c5b8e9e456065a00294d1e5f5f9facf5/LICENSE.md))
- **Artery AT32F423 Firmware Library** — Clear BSD / Artery copyright notice ([upstream LICENSE](https://github.com/ArteryTek/AT32F423_Firmware_Library/blob/a60472b248c39034f111ac17e7b1286549594435/LICENSE))
- Hardware pinout and protocol research cross-checked against public community documentation including [OpenRTX (RT-4D)](https://github.com/OpenRTX/OpenRTX), [uv-k5-firmware-custom](https://github.com/OneOfEleven/uv-k5-firmware-custom), and BK4819 register documentation.

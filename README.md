# DM-UV4R controller firmware, reconstructed HF6853 baseband and Web CPS

[English](README.md) · [中文说明](README_ZH.md)

[![License: MITNC-1.0](https://img.shields.io/badge/License-MITNC--1.0-red.svg)](LICENSE)
[![declauded](https://raw.githubusercontent.com/delip/declauded/main/declauded.svg)](https://github.com/delip/declauded)

**The DM-UV4R has separate controller and baseband firmware.** The AT32F423 controller runs this project’s FreeRTOS application. **HF6853 digital baseband firmware 2.0.0.0 is a reconstruction of factory FM100B 1.2.0.32** that retains the original AMBE vocoder. The controller communicates with the baseband over UART.

> [!IMPORTANT]
> **Starting with controller firmware 0.4.0, we no longer guarantee compatibility with the factory HF6853 baseband firmware.** Flashing the controller via PTT leaves the installed baseband unchanged.

**DMR is the only digital voice protocol the current baseband firmware supports.** We have reconstructed its protocol logic as buildable source code. The controller handles MDC1200 and APRS in analog FM mode.

| Component | Distribution | Installation |
| --- | --- | --- |
| [AT32F423 controller](firmware/README.md) | Source in `firmware/`. Releases include `dmuv4r-firmware.bin` and HEX | Hold PTT at power-on and use Firmware & Backup in Web CPS |
| [Reconstructed HF6853 baseband](hf685x/README.md) | Closed-source application distributed as a binary delta. Supply your own `FM100B_V1.2.0.32_20260130.bin` | Boot normally, open Settings → Serial console and use Firmware & Backup → HF6853 |
| [Web CPS](web-cps/README.md) | Bilingual static web app with Web Serial and an optional local Python bridge | Run on a computer. Programming, version queries and each firmware update have separate workflows |

![DM-UV4R English UI preview](docs/images/ui-preview-en.png)

The controller supports English and Chinese menus, FM and DMR channels and VFO, call history, SMS browsing, MDC1200, APRS, power settings and channel resume. Web CPS edits 1,024 channels, 250 zones, DMR contacts, RX groups and device settings.

> [!WARNING]
> **Identify which chip you are updating first.** The two chips have separate storage, backup and recovery procedures. Hardware revisions, ultra-low power and recovery after power loss still need wider testing. Keep power and the serial connection stable. Follow local radio regulations. This work in progress is provided as is, without warranty.

## Why the HF6853 application source remains private

We reconstructed the DMR implementation from the behavior and binary layout of the factory firmware. The project includes data tables recovered from the factory image, and the build retains the original AMBE vocoder. We have yet to establish which recovered material we can redistribute or complete our review of voice codec patents and licensing. For these reasons, we are keeping the baseband application source private for now.

The public repository provides the controller and baseband reader source, the Flash map and binary deltas. Web CPS assembles the update locally using your copy of the factory file. This avoids distributing a complete factory image or the vocoder directly. The deltas still require separate review. See [baseband distribution and licensing](hf685x/README.md#distribution-and-licensing).

## Digital voice protocol roadmap

| Stage | Status | What to verify |
| --- | --- | --- |
| DMR reconstruction | 2.0.0.0 builds from private source | One radio has booted, reached digital receive standby and carried voice. Test two-way calls in direct and repeater modes separately, channel switching and long-term stability. |
| Feasibility of other protocols | Pending evaluation | Consider candidates such as M17, D-STAR and System Fusion. Check access to baseband samples, modulation support, real-time processing capacity, memory and codec licensing for each. |
| Receive and transmit prototypes | Depends on feasibility | Verify frame synchronization, decoding and audio output with known signals. Then check transmit timing and two-way interoperability with reference radios. |
| Controller and Web CPS integration | Depends on hardware interoperability | Add channel modes, radio menus and programming options. Run regression tests for FM and DMR. |

These candidates are exploratory. We have set no implementation order or release dates.

## Using a Release Package (Recommended for End Users)

Extract `dmuv4r-<version>.zip` and open `web-cps/index.html` in desktop Chrome or Edge. On macOS with a PL2303 cable, double-click `web-cps/reconnect.command` or run `python3 web-cps/local.py`, then select your port. Use the controller, CPS and bridge from the same release. See `manifest.json` and `SHA256SUMS.txt` in the archive for key artifacts and checksums.

### Check the installed versions

Disconnect any programming session. Boot normally, open Settings → Serial console and choose **Firmware & Backup → Read current firmware versions**. CPS displays the controller build and the live HF6853 reply. No file or MENU hold is required. Older controllers may only expose a cached baseband version, which CPS labels. The release tag, codeplug protocol v1/v2/v3 and baseband version are independent.

### Back up and flash the controller

1. Keep a restorable controller application such as your own factory V3.16 application HEX. **Installing the Dumper via PTT overwrites the entire 246 KiB controller application area.** A subsequent capture reflects that installation.
2. For a controller backup, follow steps 1 and 2 in Firmware & Backup. Power off, hold PTT at startup, release it when the green LED lights and flash the Dumper. Restart normally and save the ZIP. Selecting all regions captures the controller bootloader, system boot memory, user data and controller SPI NOR including calibration and fonts. **This ZIP excludes the baseband.**
3. Enter PTT mode and use step 3 to install the bundled controller firmware or your own complete application. Use only applications starting at `0x08002800`. Never flash a full-chip HEX containing the bootloader. Step 4 can extract the codeplug from `spi-nor.bin` for review and writing. See the [Flash map and protected regions](docs/flash-layout.md#english).

### Back up or update the baseband (optional)

Use a bridge-capable controller and follow the [baseband wizard](hf685x/README.md#applying-a-binary-patch). Select your factory BIN. CPS checks its SHA-256 and builds the images locally. Let CPS request the bridge, then hold the four-dot MENU key for two seconds when prompted on the radio.

- **Backup** temporarily rewrites two baseband application sectors. Save the ZIP after two matching reads and follow the prompts to restore the pre-backup version. This restore operation only removes the temporary reader.
- **Update to 2.0.0.0** rewrites all 373 baseband application sectors, including the unchanged vocoder. The delta reduces distribution size. Reinstalling the same version still rewrites the entire application. The baseband boot region, RF records and environment are preserved. Recovery after interruption of a full update remains unverified.

## Building & Testing from Source

Install GNU Make, a host C compiler, Arm GNU Toolchain, Python 3, QEMU and Chrome or Chromium. The first build downloads pinned FreeRTOS and AT32 SDK sources. See the [controller build guide](firmware/README.md#build-and-test) for offline builds.

```sh
make                         # AT32 application and controller Dumper
make test                    # Controller, Dumper, Web CPS and mock serial tests
make -C hf685x/dumper test   # Separate HF6853 reader
make release                 # Assemble a matching archive in dist/
```

[`dumper-restorer/`](dumper-restorer/README.md) provides the controller backup and merge tools. `make release` copies the existing deltas to `web-cps/hf-delta.js`. The closed-source baseband application is built separately. The release excludes radio dumps and complete flashable baseband images.

## License & Third-Party Notices

This project is licensed under the **MIT + NO CLAUDE License (`MITNC-1.0`)** (`LicenseRef-MITNC-1.0`; upstream: [the-shop/mitnc](https://github.com/the-shop/mitnc)) — see [LICENSE](LICENSE).

- **Source-available, not OSI Open Source**: `MITNC-1.0` grants MIT-style permissive rights (including commercial use) to everyone **except Anthropic, PBC** and its affiliates, crawlers, training/evaluation pipelines, products, and internal research models (`NC` stands for **No Claude**, not non-commercial). Independent third-party users remain free to use their own chosen tools without granting Anthropic any rights.

Third-party components fetched at build time remain under their respective licenses:
- **FreeRTOS Kernel** — MIT License ([upstream LICENSE](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/9b777ae5c5b8e9e456065a00294d1e5f5f9facf5/LICENSE.md))
- **Artery AT32F423 Firmware Library** — Clear BSD / Artery copyright notice ([upstream LICENSE](https://github.com/ArteryTek/AT32F423_Firmware_Library/blob/a60472b248c39034f111ac17e7b1286549594435/LICENSE))
- Hardware pinout and protocol research cross-checked against public community documentation including [OpenRTX (RT-4D)](https://github.com/OpenRTX/OpenRTX), [uv-k5-firmware-custom](https://github.com/OneOfEleven/uv-k5-firmware-custom), and BK4819 register documentation.

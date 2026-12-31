# DM-UV4R controller firmware, reconstructed HF6853 baseband and Web CPS

[English](README.md) · [中文说明](README_ZH.md)

[![License: MITNC-1.0](https://img.shields.io/badge/License-MITNC--1.0-red.svg)](LICENSE)
[![declauded](https://raw.githubusercontent.com/delip/declauded/main/declauded.svg)](https://github.com/delip/declauded)

The AT32F423 controller runs FreeRTOS and handles the panel, analog FM, signaling and programming. The HF6853 handles digital voice and APRS. Its firmware was reconstructed from factory FM100B firmware and retains the original AMBE vocoder.

## Mode support

**Pair controller v1.0.0 with HF6853 multimode baseband 2.1.0.0.** All modes share one codeplug. Change channels to switch modes without reflashing. Every mode except DMR is experimental. Simplex results apply to the radios tested.

| Mode | Status | RX, TX and limitations |
| --- | --- | --- |
| DMR | Supported | Simplex and repeater, group and private calls, memory and VFO |
| YSF / C4FM DN | Experimental | Memory channels. Simplex voice and callsign display tested with an FTX-1. Split-frequency access implemented, live repeater testing pending. No VW or WIRES-X |
| NXDN 4800 | Experimental | Simplex RX and TX tested. RAN, group and individual calls. Split frequencies configurable, repeater operation unverified |
| D-STAR DV | Experimental | Simplex only. Two-way voice tested with Icom. MY / UR callsigns only, no RPT1, RPT2 or gateway routing |
| P25 Phase 1 | Experimental | Conventional clear group calls. Offline RX and TX tests only, on-air interoperability unverified. No trunking or Phase 2 |
| M17 | Experimental | Clear Codec 2 3200 voice, CAN and callsigns. Offline RX and TX tests only, on-air interoperability unverified. No gateway |
| Analog FM | Experimental | Memory and VFO RX and TX with CTCSS / DCS |
| MDC1200 | Experimental | ID signaling on FM, enabled per channel for TX and RX |
| APRS | Experimental | Dedicated channel type. Baseband Bell 202 at 1200 baud for positions and messages |

Install the controller first. Follow the [baseband guide](hf685x/README.md#applying-a-binary-patch) to update the HF6853 separately using your factory BIN. Hold MENU again when prompted after extension installation. Set your identity and TX permissions in [Web CPS](web-cps/README.md#experimental-digital-voice). AM and SSB are unsupported.

## Components and installation

> [!IMPORTANT]
> **Starting with controller firmware 0.4.0, we no longer guarantee compatibility with the factory HF6853 baseband firmware.** Flashing the controller via PTT leaves the installed baseband unchanged.

| Component | Distribution | Installation |
| --- | --- | --- |
| [AT32F423 controller](firmware/README.md) | Source in `firmware/`. Releases include `dmuv4r-firmware.bin` and HEX | Hold PTT at power-on and use Firmware & Backup in Web CPS |
| [Reconstructed HF6853 baseband](hf685x/README.md) | Closed-source application distributed as a binary delta. Supply your own factory BIN | Boot normally, open Settings → Serial console and use Firmware & Backup → HF6853 |
| [Web CPS](web-cps/README.md) | Bilingual static web app with Web Serial and an optional local Python bridge | Run on a computer. Programming, version queries and each firmware update have separate workflows |

![DM-UV4R English UI preview](docs/images/ui-preview-en.png)

The controller supports English and Chinese menus, call history, SMS browsing and channel resume. Web CPS edits 1,024 channels, 250 zones, DMR contacts, RX groups and device settings.

> [!WARNING]
> **Identify which chip you are updating first.** The two chips have separate storage, backup and recovery procedures. Hardware revisions, ultra-low power and recovery after power loss still need wider testing. Keep power and the serial connection stable. Follow local radio regulations. This work in progress is provided as is, without warranty.

## Why the HF6853 application source remains private

The reconstructed baseband uses tables recovered from the factory image and retains the AMBE vocoder. We keep its application source private while we review redistribution rights, codec patents and licensing. Web CPS applies the delta locally to your factory file. See [distribution and licensing](hf685x/README.md#distribution-and-licensing).

## Digital voice protocol roadmap

| Mode | Progress | Next checks |
| --- | --- | --- |
| DMR | Rebuilt from source with simplex and repeater support | Improve voice quality and long-term stability |
| YSF DN | Simplex voice and callsign display | Verify split-frequency access on live repeaters and test more radios |
| NXDN 4800, D-STAR DV | Simplex voice tested | Test more radios and longer calls |
| P25 Phase 1, M17 | Offline RX and TX tested | Verify interoperability on air |

## Using a Release Package (Recommended for End Users)

Extract `dmuv4r-<version>.zip` and open `web-cps/index.html` in desktop Chrome or Edge. On macOS with a PL2303 cable, double-click `web-cps/reconnect.command` or run `python3 web-cps/local.py`, then select your port. Use the controller, CPS and bridge from the same release. See `manifest.json` and `SHA256SUMS.txt` in the archive for key artifacts and checksums.

Disconnect the programming session and open **Firmware & Backup**. To check both versions, boot normally, open Settings → Serial console and select **Read current firmware versions**.

- **Controller** — Hold PTT at power-on and release it when the green LED lights. Installing the Dumper replaces the current application. Keep a restorable application file first. Never flash a full-chip HEX containing the bootloader. See [controller backup and flashing](web-cps/README.md#主控备份与刷写--controller-backup-and-flashing).
- **Baseband** — Follow the [baseband wizard](hf685x/README.md#applying-a-binary-patch). Backup installs a temporary reader that you must remove afterward. The public updater rewrites the entire baseband application. Keep power and the cable connected.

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
- [Third-party notice for D-STAR parameter maps](THIRD_PARTY_NOTICES.md)

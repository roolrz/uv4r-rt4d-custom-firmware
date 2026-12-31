# HF6853 reconstructed baseband and Flash layout

[English](README.md) · [中文说明](README_ZH.md)

The HF6853 digital baseband application was reconstructed from factory FM100B firmware and retains the original AMBE vocoder. Its source remains private. This repository provides [reader source](dumper/), a Flash map and a [binary delta](../web-cps/hf-delta.js). Web CPS uses your factory BIN to assemble and verify the update locally.

HF6853 **2.1.0.0 Multimode** includes DMR, YSF DN, NXDN 4800, P25 Phase 1, D-STAR DV, M17 and APRS in one installation. Switch modes by changing channels. All modes except DMR are experimental. See [tested capabilities](../README.md#mode-support).

**Starting with controller firmware 0.4.0, we no longer guarantee compatibility with the factory HF6853 baseband firmware.** The factory BIN serves as input for local patching. PTT updates only the [AT32 controller](../firmware/README.md). Its [backup](../docs/flash-layout.md#english) contains the controller’s `spi-nor.bin` and excludes the baseband NOR.

## Identify the installed version

Boot normally and open Settings → Serial console. In Web CPS choose **Firmware & Backup → Read current firmware versions**, or send `version` in the console. This query leaves the bridge closed and does not write Flash. `HF=NA` means the baseband did not reply.

**The wizard checks compatibility separately.** It identifies supported images by the application CRC and stops on an unknown image. Use the Web CPS and local bridge from the same release for backup, restore and update.

## Flash map

We checked two identical reads from one DM-UV4R against the FM100B V1.2.0.32 update. Its external baseband NOR reports JEDEC ID `0xC84015` and holds 512 sectors of 4 KiB each, totalling 2 MiB. Both endpoints are inclusive physical byte offsets from the start of the NOR. Other hardware revisions and firmware versions require separate verification.

| Physical range | Size | Contents | Baseband update policy |
| --- | ---: | --- | --- |
| `0x000000–0x00FFFF` | 64 KiB | Bootloader, boot metadata and reserved space | Preserve |
| `0x010000–0x010FFF` | 4 KiB | Device records labelled `RF Firmware` in the partition table | Preserve device contents |
| `0x011000–0x185FFF` | 1,492 KiB | Application, AMBE vocoder, record checksums, padding and RBL metadata | Erase and program all 373 sectors on update |
| `0x186000–0x186FFF` | 4 KiB | Blank on the sample | Preserve |
| `0x187000–0x18EFFF` | 32 KiB | Multimode extension, 8 sectors | Write blank sectors only, skip matching sectors and stop on unknown data |
| `0x18F000–0x1EFFFF` | 388 KiB | Blank on the sample | Preserve |
| `0x1F0000–0x1FEFFF` | 60 KiB | Environment and configuration | Preserve device contents |
| `0x1FF000–0x1FFFFF` | 4 KiB | Last environment sector, labelled `NET info` | Preserve device contents |

The factory update spans 373 sectors. Package offset `0` maps to NOR offset `0x011000`. Each 32-byte application record has two additional checksum bytes. The RBL metadata occupies `0x185F9A–0x185FFF`. Never use decoded program addresses as physical erase or write offsets.

## Read-only dumper

The [ARM reader](dumper/dump.c) queries the JEDEC ID and reads sequential blocks from the baseband NOR. It sends frames on UART2 at 115200 8N1. The [host receiver](dumper/listen.py) listens passively. Neither component implements voice coding, Flash erase or programming. The reader excludes internal ROM, OTP and main controller storage.

> **Read-only describes the running reader.** Installing it on the test radio changed two application sectors. A capture includes whatever was present during collection, including the installed reader. It cannot certify the pre-install contents. Web CPS installs and removes the temporary reader using the supplied factory BIN and bundled deltas. Never send the raw `reader.bin` to a firmware updater or Web CPS.

Build from the repository root with GNU Make and the Arm GNU bare-metal toolchain. Tests require Python 3.9+ on a POSIX system and QEMU with `qemu-system-arm`. They use synthetic Flash data and a pseudo-terminal. No radio or factory package is needed.

```sh
make -C hf685x/dumper
make -C hf685x/dumper test
```

The output is `hf685x/dumper/build/reader.bin`. The reference build is 836 bytes. The following alternatives require an authorized device **already streaming reader frames** on a dedicated receive port, or a binary UART recording starting at block zero. A stock radio does not emit these frames. Use a new output directory each time.

```sh
cd hf685x/dumper
python3 -B listen.py --port "$HF_DEDICATED_RX" build/private/live
python3 -B receive.py /path/to/recording.raw build/private/recorded
```

The receiver checks frame CRCs, block order, device identity and two consecutive full passes before saving `nor.bin` and `manifest.json` with a SHA-256 digest. Keep both private. A dump can contain factory software and device-specific settings.

## Applying a binary patch

| Base file | Expected value |
| --- | --- |
| Factory update | `FM100B_V1.2.0.32_20260130.bin` |
| File size | 1,527,808 bytes |
| SHA-256 | `f8f84eaf8779fad28914204d75732bb48390aec57679a91f61129420d75d7c01` |

1. Use a controller build with `hf bridge flash` and `hf bridge rx`. Disconnect any codeplug session and open **Firmware & Backup → HF6853**. For macOS with a PL2303 cable, run `python3 web-cps/local.py` and select the serial port.
2. Back up first. Select the operation and supply the factory BIN listed above. Web CPS checks its size and SHA-256, then verifies the images it builds locally.
3. Boot normally, open Settings → Serial console, release all keys and click **Next**. When prompted, hold the four-dot MENU key for two seconds and follow the wizard. Keep power and the cable connected.

### Backup and restore

Backup temporarily installs a reader at `0x185000` and `0x011000`. After two matching reads, keep the ZIP private. It contains `nor-captured.bin` with the reader installed, `nor-derived.bin` with the two original sectors restored, and `manifest.json` with both SHA-256 hashes. Never flash either file as an update.

When prompted, hold red BACK for two seconds to leave RX, then request the bridge again to complete restoration. If interrupted, return to Serial console and select **Resume backup** for two fresh reads or **Restore pre-backup version** to remove the reader. **Remove the reader even after cancellation or a failed read.** This procedure only handles recognized readers and known installation or removal states. It cannot roll back a regular update.

### Updating the application

Install controller v1.0.0 first and choose 2.1.0.0 Multimode. If the wizard writes extension sectors, stay on Serial console, click Next and hold the four-dot MENU key again for two seconds. The wizard reconnects and verifies the extension before writing the application. A matching extension needs only one confirmation.

The delta builds the image locally. Even on reinstall, the public wizard rewrites all 373 application sectors, including the unchanged vocoder. It checks the full application CRC before and after writing. Updating directly after an interrupted backup overwrites the reader and discards the unfinished capture.

**Power loss during an update may prevent the baseband from booting.** Removing the reader cannot repair an interrupted application update. Recovery after power loss remains unverified.

## Distribution and licensing

**Copyright.** A complete update would redistribute factory code and third-party components. We have not confirmed redistribution rights for them. Applying a patch locally lets users reuse their own authorized copy. The repository license gives no rights to third-party components. Patch contents still require review. See the [WIPO copyright FAQ](https://www.wipo.int/en/web/copyright/faq-copyright).

**Backups.** Use the reader only where authorized. Permission to make a personal backup does not imply permission to share it or circumvent access controls. For example, see [China's Software Protection Regulations, Article 16](https://www.cac.gov.cn/2013-02/08/c_126468744.htm) and [Copyright Law, Articles 49–50](https://wb.flk.npc.gov.cn/flfg/PDF/3d00c03d87cf4863878081a3e1b54638.pdf#page=8).

**Patents.** Voice coding technologies such as AMBE may involve patents. Applicable rights depend on jurisdiction, patent status, claims and licenses. Preserving the original vocoder and distributing only differences does not grant a patent license. No jurisdiction-specific patent clearance has been performed. See the [WIPO patent FAQ](https://www.wipo.int/en/web/patents/faq_patents).

# HF6853 reconstructed baseband firmware 2.0.0.4

[English](README.md) · [中文说明](README_ZH.md)

**2.0.0.4 is an HF6853 application reconstructed at the original addresses from factory FM100B 1.2.0.32.** Its layout comprises 1,960 code ranges built from source and runtime libraries, 1,118 typed data ranges and one AMBE vocoder. The 87,660 vocoder bytes come unchanged from the factory image. These counts describe the build. They do not establish behavioral equivalence across all paths.

**Build and distribution are separate steps.** The application is compiled in a separate closed-source project. In this source tree, `patches/hf_delta.py` compares previously built images with pinned hashes to generate compressed sector XOR masks. `make release` copies the existing [hf-delta.js](../web-cps/hf-delta.js) into Web CPS. The browser applies the masks to your factory BIN and verifies the result. This directory provides buildable [reader source](dumper/). The complete baseband image and application source are excluded.

**Starting with controller firmware 0.4.0, we no longer guarantee compatibility with the factory HF6853 baseband firmware.** The factory BIN serves as input for local patching. PTT updates only the [AT32 controller](../firmware/README.md). Its [backup](../docs/flash-layout.md#english) contains the controller’s `spi-nor.bin` and excludes the baseband NOR.

## Identify the installed version

Boot normally, open Settings → Serial console and select **Firmware & Backup → Read current firmware versions** in Web CPS. Alternatively, send `version` on the controller console. Reading versions leaves the bridge closed and writes no Flash. The device CRC used by the updater covers the physical application region.

| HF6853 application | Live controller reply field | Device application CRC |
| --- | --- | --- |
| Factory FM100B 1.2.0.32 | `HF=01020032` | `0x0294A822` |
| Reconstructed 2.0.0.0 | `HF=02000000` | `0x30F52EB6` |
| Reconstructed 2.0.0.4 | `HF=02000004` | `0x2B41A16D` |

`HF=NA` means no valid reply arrived for this query. Older controllers may expose only cached data. A version string cannot verify the application contents. The updater checks the device CRC independently.

**Validation scope**

Version 2.0.0.4 optimizes DMR sync search to reduce command timeouts under sustained carrier activity. One DM-UV4R completed digital standby and repeater PTT checks. The last fully captured PTT sequence showed a 2 ms bias command response. Remote voice quality, long-term stability and the full browser update still need hardware validation.

## Flash map

We checked two identical reads from one DM-UV4R against the FM100B V1.2.0.32 update. Its external baseband NOR reports JEDEC ID `0xC84015` and holds 512 sectors of 4 KiB each, totalling 2 MiB. Both endpoints are inclusive physical byte offsets from the start of the NOR. Other hardware revisions and firmware versions require separate verification.

| Physical range | Size | Contents | Baseband update policy |
| --- | ---: | --- | --- |
| `0x000000–0x00FFFF` | 64 KiB | Bootloader, boot metadata and reserved space | Preserve |
| `0x010000–0x010FFF` | 4 KiB | Device records labelled `RF Firmware` in the partition table | Preserve device contents |
| `0x011000–0x185FFF` | 1,492 KiB | Application, AMBE vocoder, record checksums, padding and RBL metadata | Erase and program all 373 sectors on update |
| `0x186000–0x1EFFFF` | 424 KiB | All `0xFF` on the sample, purpose unknown | Preserve |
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
2. Choose **Back up baseband** first, then **Update to 2.0.0.4** when ready. Each operation requires your own extracted factory BIN listed above. Web CPS checks the full size and SHA-256, applies the [compressed sector deltas](../web-cps/hf-delta.js) locally and verifies each result. The target 2.0.0.4 SHA-256 is `a5f3616fb08fd7a640c6b36a2d163014c751539ca66624325f12496921593f1e`.
3. Start normally, open Settings → Serial console, release all keys and click **Next** to request the bridge. Within 20 seconds of the prompt, hold four-dot MENU alone for 2 seconds. Once confirmed, click **Next** within 25 seconds. CPS checks the entire application CRC without querying the startup version. An update accepts factory 1.2.0.32, 2.0.0.0, 2.0.0.4, all three temporary readers and recognized two-sector installation or removal boundaries. After a failed backup, return to Serial console to update directly. This replaces the reader and discards the chance to finish the previous capture. Reinstalling 2.0.0.4 rewrites all 373 application sectors. Unknown CRCs stop the update. CPS checks the CRC again after programming. Keep power and cable connected.
4. Backup temporarily rewrites `0x185000` and `0x011000`. After two identical full passes, keep the ZIP private. It contains `nor-captured.bin` with the reader installed, `nor-derived.bin` with the two original sectors substituted, and both SHA-256 hashes in `manifest.json`. Never flash either file as an update.
5. When prompted, hold red BACK for 2 seconds to leave RX. Request the bridge again and confirm on the radio to restore the pre-backup version, even if reading failed or was cancelled. If reading or bridge closure failed after installing the reader, return to Serial console first. Hold red BACK for 2 seconds if still in the bridge. Choose **Resume backup** with the same factory BIN for two fresh passes without reinstalling the reader. To remove the reader immediately, choose **Restore pre-backup version**. Recovery accepts only known reader images and specific completed erase or write states of those two sectors. It cannot roll back a regular upgrade. Restart normally when finished.

All three readers completed two simulated QEMU passes. The reader based on 1.2.0.32 produced two identical 2 MiB captures on one radio, followed by restoration of its factory application. The 2.0.0.0 and 2.0.0.4 readers and browser backup workflow still need hardware validation.

**The patch is applied locally. Updates rewrite the entire application.** CPS applies the 159-sector patch to factory V1.2.0.32 in memory, then applies a seven-sector patch to the resulting 2.0.0.0 image. It verifies SHA-256 and CRC at each step. Only 2.0.0.4 is installed. CPS erases and programs all 373 sectors individually, starting with the 371 sectors at `0x012000–0x184FFF`, followed by the reset entry at `0x011000` and the RBL metadata sector at `0x185000`. All 24 sectors containing the vocoder are rewritten. The 87,660 vocoder bytes are identical to the factory data. Power loss can prevent startup. The two-sector backup restore cannot repair an interrupted full update. Recovery from such an interruption remains unverified.

## Distribution and licensing

**Copyright.** A complete update would redistribute factory code and third-party components. We have not confirmed redistribution rights for them. Applying a patch locally lets users reuse their own authorized copy. The repository license gives no rights to third-party components. Patch contents still require review. See the [WIPO copyright FAQ](https://www.wipo.int/en/web/copyright/faq-copyright).

**Backups.** Use the reader only where authorized. Permission to make a personal backup does not imply permission to share it or circumvent access controls. For example, see [China's Software Protection Regulations, Article 16](https://www.cac.gov.cn/2013-02/08/c_126468744.htm) and [Copyright Law, Articles 49–50](https://wb.flk.npc.gov.cn/flfg/PDF/3d00c03d87cf4863878081a3e1b54638.pdf#page=8).

**Patents.** Voice coding technologies such as AMBE may involve patents. Applicable rights depend on jurisdiction, patent status, claims and licenses. Preserving the original vocoder and distributing only differences does not grant a patent license. No jurisdiction-specific patent clearance has been performed. See the [WIPO patent FAQ](https://www.wipo.int/en/web/patents/faq_patents).

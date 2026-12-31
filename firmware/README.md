# DM-UV4R AT32F423 controller firmware (FreeRTOS)

[English](README.md) · [中文说明](README_ZH.md)

Run the build, test and local packaging commands from a **source checkout**. For a prebuilt release, see [Using a Release Package](../README.md#using-a-release-package-recommended-for-end-users).

The AT32F423 application starts at `0x08002800`. Its HEX file excludes the bootloader. See the [Flash map and protected regions](../docs/flash-layout.md) before flashing.

**Starting with controller firmware 0.4.0, we no longer guarantee compatibility with the factory HF6853 baseband firmware.** The controller communicates with the HF6853 over USART3. The [closed-source reconstruction](../hf685x/README.md) retains the factory AMBE vocoder and is delivered separately as a Web CPS delta. Building or flashing this controller over PTT leaves the baseband unchanged.

The firmware uses the Cortex‑M4F port of [FreeRTOS Kernel V11.3.0](https://github.com/FreeRTOS/FreeRTOS-Kernel/tree/V11.3.0) and the [Artery AT32F423 SDK](https://github.com/ArteryTek/AT32F423_Firmware_Library). The linker targets the 256 KiB Flash, 48 KiB SRAM variant and reserves the lowest 2 KiB of SRAM for boot handoff. Pin assignments were cross-checked against the factory firmware and the [RT‑4D pin map](https://github.com/OpenRTX/OpenRTX/blob/v0.4.5/platform/targets/RT-4D/pinmap.h). Some experimental RF features still need hardware validation.

[Controls](#home-screen-calls-menus-and-keys) · [Serial console](#serial-console-and-swd) · [Build and test](#build-and-test) · [PTT flashing](#ptt-packaging-and-flashing)

## Directory layout

- `src/app/` contains startup code and the radio, device and input tasks.
- `src/board/` contains board drivers, keypad and LCD code, startup assembly and the linker script.
- `src/radio/` handles FM, CTCSS/DCS, MDC1200, APRS, DMR, YSF and experimental digital voice control, and the HF6853 serial link.
- `src/storage/` implements the codeplug format, SMS storage and VFO persistence.
- `src/service/` parses CPS frames and console commands.
- `src/ui/` contains the UI task, language catalogs (`i18n.c`, `locales/en.inc`, `locales/zh.inc`), channels, zones, icon menus, screens, editors, messages and serial services. Internal interfaces are in `ui.h`.
- `tools/` holds host utilities. `tests/host/` and `tests/qemu/` cover host and system tests. `ptt.py` and `console.py` remain available in the firmware directory.

## Current features

- **Diagnostics** shows battery voltage from the ADC, SPI Flash ID, HF6853 startup state and UART statistics. Use the arrows to switch pages.
- **Channels** reads the factory codeplug, skipping empty or unusable slots. The list shows original slot numbers, the selected mode and GBK channel names. Unnamed channels display their RX frequency. The home screen displays the full 16-byte name.
- **FM** supports VFO operation, voice RX/TX, wide and narrow bandwidths, RSSI, squelch, monitor and scanning. Channels retain factory RX/TX frequencies, power, timeout and CTCSS/DCS settings. Carrier detection and tone matching control speaker audio.
- **DMR** uses the channel frequencies, color code, time slot, radio ID, contacts and RX groups from the codeplug. It supports incoming voice calls and PTT calls. Encrypted DMR, AM/SSB and full compatibility with factory PC programming software remain unimplemented or unverified.
- **YSF DN** supports simplex group calls and experimental repeater access on memory channels. The display shows callsigns and DG-ID. See [YSF setup](#ysf-dn).
- **Messages** browses four types of factory records, saves presets as drafts and deletes presets. The side keys scroll text rendered with the factory font. Records retain their original format. HF6853 SMS transfer and text editing are pending.
- **Backlight** uses the factory brightness and timeout. Keypresses and incoming calls wake the display.
- **CPS** uses USART6 for the factory handshake and 1 KiB reads. PA12 switches from PTT to serial RX on service pages. PC programming limits writes to known codeplug partitions, buffers four blocks, writes one sector and verifies it by reading it back. Normal operation reports status on USART6 TX.

## FreeRTOS tasks

All four tasks have static stacks. The tick period is 1 ms. Higher numbers indicate higher priority.

| Task | Priority | Responsibilities |
| --- | --- | --- |
| `task_radio` | 4 | Owns the HF6853, BK4819, RX/TX transitions and call audio routing. Reads PTT directly and yields for at least one tick per iteration. |
| `task_device` | 3 | Samples the battery ADC every 500 ms, determines the low-voltage TX inhibit state and manages backlight PWM, LEDs and SWD. |
| `task_input` | 2 | Scans every 10 ms, accepts a key after two matching samples and queues timestamped changes in a 32-entry static queue. |
| `task_ui` | 1 | Handles menus, long presses, key repeat, LCD, codeplug, SPI NOR and programming protocols, normally every 20 ms. |

The UI submits a complete radio request in one operation. The radio task reads the battery snapshot, detects PTT release directly and publishes RX, TX and fault states. Higher-priority tasks continue while the UI draws the LCD or waits for SPI NOR. DAC prompt tones are pending.

## Home screen, calls, menus and keys

The main menu uses an icon carousel. The standby and incoming-call footers in this preview show an earlier layout.

![DM-UV4R firmware preview on the 128×64 LCD](../docs/images/ui-preview-en.png)

The LCD supports English ASCII and Chinese using the factory GBK font. If the Chinese font is unavailable, the UI falls back to English.

- **Status bar.** The 11-segment S-meter uses `S1..S9` from `-141..-93 dBm`, `S9+10` at `-83 dBm` and `S9+20` at `-73 dBm`. The adjacent `dBm` reading comes from BK4819 `REG67` using `rssi/2 - 160 dBm` for FM or HF6853 signal quality for DMR. An invalid reading displays `--dBm`. The right side shows power (`L`/`H`/`U`, inverted when following global power), keypad lock, scan and battery icons.
- **Memory mode.** The centered channel name uses 7×16 English or 14×16 Chinese glyphs. Below it, the left side shows A/B and `Z<zone>/<channel>` or `ALL/<channel>`. The right side shows `YSF DN`, `DMR T<slot>C<color code>`, the FM tone, `FM-N` or `FM-W`.
- **VFO mode.** The frequency appears in large type above A/B, `VFO S<squelch>` and the tuning step.
- **Calls.** The status bar stays visible. DMR shows the caller or destination ID, direction and slot, plus group or private call type on TX. FM TX shows transmit frequency and tone. The four-dot `MENU` key still opens the menu during incoming calls.
- **Footer.** The green key selects `Call` in DMR or `Sig.` in FM. The red key selects `A/B` or `Stop` while scanning. Numeric input changes these to `OK` and `Cancel`. The footer displays `Hold * unlock` when locked and `Release PTT` on TX. Monitor, RX-only status, faults, notices and MDC/APRS banners temporarily take priority.
- **Menu.** Use the arrows to cycle through centered 24×24 icons with captions. Use 1–7 in FM and DMR or 1–4 in YSF and experimental digital modes. Hold MENU for about 0.65 seconds on the home screen to edit the current mode. The radio remembers the last parameter separately for FM and DMR in VFO and memory modes. Confirm to return home or press BACK to cancel. Power settings follow the persistence rules below.
- **Idle display.** The center of the DMR footer shows TG for a group, ID for a private call or ALL for all-call. Scanning, lock and notices take priority. FM memory mode shows RX frequency and offset direction.

YSF shows the DG-IDs or RX-only status in the footer. During reception it shows the caller’s callsign. Press green or hold MENU to adjust DG-ID.

FM and DMR use the following menu shortcuts.

1. `Contacts` lets you set a DMR destination. FM provides read-only browsing.
2. `Zones` selects a zone or all channels.
3. `Channels` selects a channel directly.
4. `Messages` opens DMR SMS or the FM data inbox.
5. `Call log` opens DMR, MDC or APRS history according to mode.
6. `Program (FM)` or `Program (DMR)` opens mode settings. BACK returns to the main menu when opened from there.
7. `Settings` includes Display & keys, Global power, LED, Diagnostics, Serial console and PC programming.

The green RX LED follows the FM carrier, DMR activity or an incoming YSF call matching the RX DG-ID. A mismatched FM tone keeps the speaker muted. PA13 drives TX and PA14 drives RX. While PTT is held on a split-frequency DMR channel, downlink activity cannot light the RX LED. Busy-channel lockout remains active. After a digital PTT request the TX LED lights for up to 180 ms, then stays on once the baseband confirms TX. It goes out when TX ends. The initial flash alone does not confirm repeater access. SWD takes both pins while active. In GPIO mode both pins are driven low at idle.

The top knob controls power and volume. The separate four-dot key below the speaker is `MENU`/confirm. The green key to the left of `▲ ▼` opens the DMR dialer, FM signaling, YSF DG-ID or the active digital mode’s settings. The red-orange key on the right is `BACK` and switches A/B when idle. Tap or hold the arrows to repeat. The side keys use factory short-press assignments for power cycling and hold-to-monitor in FM. See the [front panel photo](https://i.ebayimg.com/images/g/vqYAAeSwskloZJtE/s-l1200.jpg).

| Screen | Controls |
| --- | --- |
| FM VFO | Tune with the arrows. Eight digits confirm automatically, e.g. `14550625` selects 145.50625 MHz. MENU accepts six or seven digits. Tap `*` to start or stop scanning. |
| Memory channel | `▲` selects the next usable channel and `▼` the previous one. Enter the factory slot and press MENU, or enter four digits to confirm automatically. A slot outside the zone switches to all channels. A failed read keeps the current channel. Tap `*` to retry a digital RF error. |
| Any home screen | Tap `#` to toggle VFO/memory while retaining the zone. Hold `#` for about 0.65 seconds to select a zone. Tap MENU for the main menu or hold for parameters. Hold `*` to lock or unlock. Green opens Call (DMR), Signaling (FM) or DG-ID (YSF). Red cancels input, stops scanning or switches A/B when idle. |
| DMR reply | During a call and for about 8 seconds afterward, press green when `Reply` appears. For group calls, select the talkgroup or the individual caller. Private calls offer the caller only. MENU sets the TX destination. Press PTT to transmit. Red cancels. Changing channel or configuration clears the shortcut. |
| Main menu | Navigate with the arrows, confirm with MENU and return home with BACK. FM and DMR have shortcuts 1–7. YSF has four entries in order, Program, Zones, Channels and Settings. Reception continues while browsing. |
| Programming | FM offers settings, signaling, Save VFO, Save as channel and radio information. DMR offers settings and radio information. YSF offers DG-ID and radio information. VFO also allows switching between FM and DMR. |
| Call dialer | Press green from DMR home or open Program (DMR) → DMR settings → Target. Use `▲`/`▼` to toggle the highlighted group/private type, enter the ID, clear with `#`, confirm with MENU or cancel with BACK. |
| Settings | Display & keys puts language first (Auto, Chinese, English) with live preview and persistence. It also controls brightness, backlight timeout, contrast and auto-lock. Next come Global power, LED, Diagnostics, Serial console and PC programming. |
| DMR messages | MENU changes folders. Use the arrows to select a record. In presets, `#` saves a draft. Press `*` then MENU to delete. BACK cancels or exits. |
| PC programming | Open Settings → PC programming and connect Web CPS when Ready appears. To back up settings, read and export the project. R counts blocks read, W counts sectors written and E counts errors. Press BACK after reading. Restart as prompted after writing. |

### Restoring the channel and language after power-off

The radio remembers the active side, each side’s channel slot, zone and VFO/memory selection, and the language preference. The latter uses bits 3–4 in byte 3 of the backward-compatible `CH1` record. On boot the radio reloads channels from the latest codeplug. If the zone no longer exists or no longer contains the channel, it tries the slot in all channels. Save the VFO frequency separately via Program (FM) → Save VFO.

The radio saves after a successful change once the home screen is visible. Temporary scan stops, incomplete numeric input and failed changes leave the record intact. Stopping a scan saves the final selection. TX, unstable power and PC connections defer saving. Cutting power immediately after a change may restore the previous verified record.

The channel log is separate from factory state and the codeplug. Both external NOR sectors at `0x14A000–0x14BFFF` were all FF in the test radio’s original backup. The firmware checks them at startup and refuses writes if it finds another format. Each 16-byte CH1 record contains a sequence number and CRC-16/X.25 and is verified after writing. Each sector holds 256 records. Rotation preserves the sector with the newest valid record. Other hardware revisions still need partition and power-loss testing.

### Selecting and entering values

For power, squelch, bandwidth, LEDs, language, color code and slot, a solid dot marks the active value. The highlighted row is the cursor. Use the arrows to move, MENU to confirm and BACK to discard. Language and display settings support live preview. After selecting CTCSS or DCS, press MENU again to enter a value.

For call destinations and TX frequencies, typing replaces the old value. The star key deletes one digit and the hash key clears the new input. A TX frequency of 0 selects simplex operation.

### Channel and global power

`L`, `H` and `U` mean low, high and ultra-low power. An inverted badge follows global power. Existing channels keep their original high/low setting. The global default is low. RX-only mode, TX inhibit and transmit timeouts still apply.

- Open the current power entry under FM settings or DMR settings. Press `#` to switch between channel and global control. Select the level with the arrows, save with MENU or cancel with BACK. Saving in global mode also changes the shared level.
- Settings → Global power changes only the shared level. Each channel keeps its own choice of whether to follow it. The same slot shares settings across FM, DMR, YSF and both sides. VFO power is independent.
- A side key assigned to power stops scanning and cycles levels temporarily. It changes the channel level for an independent channel or the shared level for a following channel. The side key does not write Flash. Save FM or DMR channel power from the menu. Use Web CPS to save YSF channel power.
- Each confirmation appends a verified 4-byte record to blank storage. Space allows 316 saves. When full, use the power record compaction option in Web CPS device settings to retain the current power, apply, write back and restart. Unknown formats or checksum failures disable on-radio saves.

FM ultra-low power uses the factory low-power bias and the minimum gain on both BK4819 TX driver stages. The factory codeplug represents only high and low. Switch back to one of these before saving a frequency or creating a channel.

DMR and YSF share the experimental HF6853 ultra-low power setting. With the matching baseband, U uses the lowest nonzero PA bias code and a reduced gain preset for both BK4819 TX driver stages, including at each DMR slot start. The controller configures a low-power channel, then sends runtime PA bias command `0xB8` after tuning and before each PTT request. TX requires a fresh successful reply while PTT remains down. The calibration tables stay unchanged. Output power in milliwatts has yet to be measured.

### Display and tuning

The UI uses the factory NOR font in GBK order for menus and codeplug names. Single-byte glyphs start at `0x19C000` and use seven columns of two bytes each. Double-byte glyphs start at `0x19E000` and use 14 columns. Logical pixels run from low to high bits within each page. Factory LCD commands at `0x080149DC` go out most significant bit first, while pixels at `0x08014A64` go out least significant bit first. The driver reverses each pixel byte on transmission. Regression tests check the wire bytes. Startup contrast is the factory setting at `+0xE9` plus 13. Only changed pages refresh.

The development build covers 136–174 MHz and 400–480 MHz. Scanning wraps within the current band, spends at least 180 ms on each frequency, pauses on signals that open squelch and resumes about 500 ms after the signal disappears. The normal VFO default is 438.500 MHz. Boot prefers the newest valid channel selection, falls back to the factory operating state and enters VFO if no channel is usable. Manual tuning resets the VFO to simplex. Temporary parameters stay in RAM. Explicit saves write the VFO frequency and factory-format settings.

## Experimental MDC1200 and APRS

Select **APRS** in Web CPS or press green from FM home to change the local channel mode. Old APRS entries load automatically. On an APRS memory channel, Program (APRS) provides power, timeout, admission, RX-only, operating mode and radio information. Use MENU to enter and BACK to return.

- **No signaling** restores analog voice and leaves CTCSS/DCS unchanged.
- **MDC1200** lets you enter the local Radio ID and view the latest received ID. Select Enable to activate it.
- **APRS** lets you set My call, Position, To call and Message, and browse received packets. Mode offers RX only, Position or Message. When APRS is inactive the cursor defaults to RX only.

On a memory channel choose Use temporarily or Save to channel. Saving No signaling removes the association. VFO settings are temporary. Return home and press PTT to transmit.

The channel list shows FM, MDC or APRS. Selecting a channel or switching A/B reloads its mode. During a memory scan APRS channels only listen. Missing TX parameters force RX-only operation and a home-screen warning. APRS reception needs no callsign.

**Use [Web CPS](../web-cps/) to persist station parameters.** Save to channel stores only the mode. Callsigns, coordinates, message text and IDs edited on the radio or console last until restart, when the CPS values return. Received history lives in RAM.

| Menu item | Behavior |
| --- | --- |
| No signaling | Ordinary FM voice |
| MDC1200 | Displays incoming PTT IDs. With a local ID set, holding PTT sends one ID burst before voice. 0000 is receive-only. |
| APRS → RX only | Receives positions and messages. PTT is inhibited. |
| APRS → Position | Hold PTT to send one manually entered position. TX stops automatically. Release and press again to repeat. |
| APRS → Message | Hold PTT to send the edited message. Releasing early truncates the packet, as in position mode. |
| Recent ID / Received | View the latest MDC1200 ID or browse APRS stations and messages. Use the arrows to page through long messages. |

For MDC1200 enter four hexadecimal digits under Radio ID. For APRS set My call with an optional SSID of 1–15. Omit SSID 0. For a position, enter six latitude digits and seven longitude digits in degrees, minutes and hundredths of a minute. Up toggles N/S and down toggles E/W. For example, 3112001213000 represents 31°12.00′N, 121°30.00′E. To send a message, set To call and Message. Save the parameters before choosing the operating mode.

Editors start with the current callsign, position or message. The first digit replaces the displayed radio ID. In letter mode use 2 and 3 for A–F. Press # to change between digits and letters. Tap 2–9 repeatedly to select a letter and wait 700 ms before entering the next letter on the same key. Key 1 enters a hyphen or punctuation, 0 a space and star deletes. MENU confirms and BACK cancels. A newly received ID or callsign appears for about 10 seconds.

The following commands also work under Settings → Serial console. Replace the example ID, callsign, location and recipient. Exit the console and select the mode on the radio. These commands never key the transmitter.

    mdc id 1234
    aprs call N0CALL-7
    aprs pos 3112.00N/12130.00E-
    aprs msg TEST-1 Hello world
    packet
    exit

- MDC1200 supports single-packet PTT ID, CRC, convolutional checks, interleaving and single-symbol error correction. Reception runs independently of the HF6853.
- APRS uses AX.25 UI, HDLC, NRZI and FCS. It supports uncompressed positions, timestamped position reception, Mic-E decoding and plain ASCII messages up to 67 characters. A message matching the local callsign and SSID is marked `->ME`. Other messages can still appear. Compressed coordinates fall back to the raw information field. CPS supports direct transmission or up to two AX.25 hops. Messages have no sequence number, automatic acknowledgment or retry.
- On the HF6853 multimode baseband, the controller submits an AX.25 UI frame. The baseband generates FCS, HDLC and NRZI, modulates Bell 202 at 1200/2200 Hz, and restores the receiver after the burst. Hold PTT until the TX lamp goes out. There is no power cycle between packets. A rejected request or missing acknowledgment never triggers analog retransmission.
- Earlier basebands retain the controller TMR7 transmitter. The RX-only HF build hands RF control back to the controller before transmission, then restarts. Both paths enforce PTT, battery, calibration, band, RX-only, busy-channel and time limits. MDC1200 continues to use BK4819 FFSK.
- Opening the console suspends reception, so `packet` normally shows `HF_RX=0` there. Check the counters since boot. `HF_TUNED` counts accepted APRS configurations, `HF_FALLBACK` counts setup or communication failures that switched RX back to the BK4819, and `HF_OK` counts baseband reports accepted by the controller.
- Host tests cover encoding, Mic-E reception and malformed frames. QEMU models registers, FIFO, timer completion and keypresses. When testing another board, check tones, deviation, FIFO order, sync polarity, PTT release and interoperability with an independent receiver. See [MDC1200 bit order](https://github.com/OneOfEleven/uv-k5-firmware-custom/blob/main/mdc1200.c), [BK4819 registers](https://github.com/OneOfEleven/uv-k5-firmware-custom/blob/main/driver/bk4819-regs.h) and [TA1JS APRS compatibility notes](https://github.com/bcanata/uv-k5-firmware-ta1js).

## Serial console and SWD

Normal operation outputs text on PA11 TX at 115200 baud, 8N1. Every second, on a new keypress or when RF status changes, a line reports the page, mode, slot, RX frequency, HF6853 and RF state, voltage and key event mask. `LED=` reports the actual GPIO input levels as PA13, PA14, BOTH, OFF or SWD. For passive monitoring connect only adapter RX and GND.

SWD starts enabled for 10 seconds. If `DHCSR.C_DEBUGEN` is set at expiry, the pins stay assigned to the debugger until that bit clears. Unplugging the debugger can leave it set. Otherwise both pins switch to LED GPIO. During that boot, `swd on` restores SWD until `swd off` or a restart. See [Cortex‑M debug status](https://support.lauterbach.com/kb/articles/arm-is-there-a-register-on-cortex-cores-that-can-be-used-by-the-target-program-to-detect-if-a-).

Run the host script from the repository root before opening Settings → Serial console on the radio. Enter commands after `DM-UV4R CONSOLE 1`. PA12 normally serves as PTT. It switches to USART6 RX only after entering the console or CPS service and stopping radio operation. Leaving the page restores PTT. Replace example port names with your own.

```sh
python3 -B firmware/tools/console.py --port /dev/cu.usbserial-2010
python3 -B firmware/tools/console.py --port /dev/cu.usbserial-2010 -c 'swd on' -c 'status' -c 'exit'
```

| Command | Behavior |
| --- | --- |
| `help` | List commands and arguments. |
| `version` | Read the controller build (`FW`) and live baseband version (`HF`). `HF=NA` means the baseband did not reply. |
| `status` | Show side, mode, slot, RX frequency, battery, HF6853 and UART drop counters. |
| `lang [auto\|zh\|en]` | Query or change language. `auto` detects the Chinese font, `zh` selects Chinese and `en` selects English. Changes take effect immediately and persist. |
| `led 13`, `led 14`, `led off` | Light PA13 or PA14 for two seconds without transmitting, or stop the test early. Unavailable while SWD owns the pins. |
| `swd status`, `swd on`, `swd off` | Inspect, enable or disable the debug pin function. |
| `vfo set 146.52000` | Set a simplex FM VFO on the active side in RAM. |
| `channel show 26`, `channel select 26` | Inspect mode and RX/TX frequencies for a factory slot, or select it. |
| `channel store 1024` | Write the current FM parameters to an empty slot and verify by readback. |
| `codeplug info`, `codeplug record 26` | Show the layout or read one full 48-byte record in hexadecimal. |
| `exit` | Return to Settings. The physical BACK key also exits. |

The line parser accepts CR, LF, CRLF and backspace, with a 99-byte limit. `channel store` uses factory 48-byte records beginning at `0x4000` and slots 1–1024. It programs only empty slots and commits the mode byte last. CPS has its own service pages.

### Live HF6853 diagnostics

The main controller records complete frames exchanged with the digital module from startup. Settings → Serial console initially pauses RF so you can inspect the startup log. Select a digital channel and use `hf on` to resume digital RX. TX stays disabled throughout the console session because USART6 RX shares PA12 with PTT. Disconnecting the cable leaves the console page open. Reconnect or press BACK to leave.

Start this command on the host before opening the console page. Substitute a valid DMR slot and your serial port for the example values.

```sh
python3 -B firmware/tools/console.py --port /dev/cu.usbserial-2110 -c 'channel select 4' -c 'hf on' --watch 15
```

If the page is already open, reconnect using `--attach`. Wait for `status` to report `RF=LISTENING` or `RF=RECEIVING` before capturing a module restart.

```sh
python3 -B firmware/tools/console.py --port /dev/cu.usbserial-2110 --attach -c status -c 'hf stats'
python3 -B firmware/tools/console.py --port /dev/cu.usbserial-2110 --attach -c 'hf clear' -c 'hf restart' --watch 12
```

| Command | Behavior |
| --- | --- |
| `hf on` / `hf off` | Enable or pause digital RX. Switch digital channels with `channel select N`. Selecting FM or VFO stops live mode. |
| `hf version` / `hf quality` | Queue a baseband version or quality query during live DMR RX. Use `version` for a direct reply with both firmware versions. |
| `hf restart` | Restart the digital module and replay startup and current DMR configuration. Also retries after a digital error. |
| `hf stats` | Show the latest version, good and bad frames, timeouts, write failures, UART drops and trace overwrites. Deliberate queue flushes do not increment `BAD`. Partial frame timeouts do. |
| `hf uart` | Show USART3 totals since boot. `ORE` means hardware overrun, `FE` framing error, `NE` noise, `PE` parity error, `FULL` software queue full and `PEAK` peak queued bytes out of 1024. One dropped byte may set several flags. |
| `hf trace` / `hf clear` | Remove and display up to eight oldest frames, or clear the log and reset its overwrite counter. |

`OK queued` acknowledges the request in the radio task. Inspect the module reply using `hf trace` or `--watch SECONDS`. Zero polls until Ctrl-C. Records take the form `HF milliseconds TX|RX full-hex-frame`. Each batch ends with `OK LOST=N`. Time comes from system ticks since boot. TX marks a completed controller write and RX a verified incoming frame. Byte four has different meanings for requests, responses and events. The 4 KiB ring buffer overwrites the oldest complete records. LOST counts overwritten frames and DROP counts lost module UART bytes. The log lives in RAM. Redirect host output to archive it.

### HF6853 serial bridge

**For Web CPS**, open Serial console. When “Hold MENU for BB” appears, release all keys and click Next in the [baseband wizard](../hf685x/README.md#applying-a-binary-patch). Hold MENU only after CPS requests confirmation. To check versions, use Read current firmware versions without opening the bridge or enabling `hf on`.

For HF updates, power on normally and open Settings → Serial console. Holding PTT at startup selects the AT32 main controller updater. The console disables physical PTT. If `hf on` is active, send `hf off` and wait for radio activity to stop. In bridge mode the main controller suspends HF startup commands, AT frame processing and automatic restarts. Both ports run at **115200 8N1 without flow control**.

**The standard build requires a two-second hold of the four-dot MENU key for bidirectional updates.** Hold it on the console page and wait for “Waiting for PC” before starting the HF updater. Alternatively, request the bridge from the host and then hold MENU at the prompt. BACK cancels. Unconfirmed requests expire after 20 seconds. A tap, a key combination or a key already held before the prompt will not confirm. Approval lasts for one connection.

| Command | Behavior | Exit |
| --- | --- | --- |
| `hf bridge probe` | Power-cycle the module and send only the fixed connection request for up to 800 ms. Host data cannot reach the module. | Automatic return to console |
| `hf bridge rx` | Forward only HF → host and discard host input. For a reader already streaming data. | Hold BACK for two seconds |
| `hf bridge flash` | Request physical confirmation. Bidirectional forwarding starts after `OK HF BRIDGE FLASH 115200`. The first host byte triggers HF power-up. | Automatic after 30 seconds without a connection, three seconds of silence after a handshake alone, or three seconds of silence after a recognized final verification response |

Run these commands from the repository root with your own port. Start the first command before opening the radio console. Run the second with the console already open and hold MENU when prompted to test the end-to-end handshake. Both tests request only a connection.

```sh
python3 -B firmware/tools/console.py --port /dev/cu.usbserial-2110 -c 'hf bridge probe'
python3 -B firmware/tools/console.py --port /dev/cu.usbserial-2110 --attach --check-bridge
```

`--check-bridge` waits for `WAIT HF MENU 2s 20s` and the complete FLASH banner, sends the connection request and waits for the console to return. To hand the port to a separate updater, use the next command. The script releases the port after physical confirmation. Skip it if you opened the bridge directly on the radio.

```sh
python3 -B firmware/tools/console.py --port /dev/cu.usbserial-2110 --attach -c 'hf bridge flash'
```

During bidirectional forwarding, Enter, Ctrl-C and `exit` are binary data. Wait for the console page to return before using `--attach`. Keep CPS and the main controller flashing script closed while the bridge is active.

The bridge recognizes FM100B .32 V1.0.16 CRC requests for the application (`0x011000–0x185FFF`) and extension (`0x187000–0x18EFFF`). Each request may cover a whole region or a single aligned 4 KiB sector. A complete reply starts a three-second idle timer. The next request cancels it. Silence during erase or programming never triggers automatic exit. This detection only controls the return to the console. The updater's write ranges stay the same.

Use a fresh connection for each batch and finish all writes in that batch before verification. On the test radio, writes after a post-write CRC query received ACKs while the data stayed unchanged. Wait for `OK HF BRIDGE CLOSED` and the prompt before holding MENU for the next batch. If the format is unknown, framing is lost or verification never arrives, confirm that the updater has finished and the module has stopped writing. Wait for at least three seconds without host transmissions, then hold BACK for two seconds.

**Write risk.** The bridge does not validate packages, addresses or CRC values. Check the result in the HF updater. Use the HF update protocol at 115200 throughout. Never send a raw BIN. The factory V1.0.16 updater may erase automatically after a handshake. Do not use it to test connectivity. A successful handshake does not establish recovery after application damage. See the [HF6853 Flash map](../hf685x/README.md).

#### Temporary HF lab build

Run `make -C firmware hf-lab`. This creates a separate controller package at `firmware/build/hf-lab/dmuv4r-panel-ptt-app.bin`. The standard build retains MENU confirmation. Use the lab build only with a trusted host. Open Settings → Serial console and check for `hf bridge lab`. Use `--attach` only while the console is open and idle. PA12 normally serves as PTT.

```sh
python3 -B firmware/tools/console.py --port /dev/cu.usbserial-2110 --attach --check-lab
```

`--check-lab` tests the handshake and waits for automatic return. Alternatively, use `hf bridge info` to identify the lab build and `hf bridge lab` to start bidirectional forwarding directly. Wait for `OK HF BRIDGE LAB 115200` before sending binary data. The standard `hf bridge flash` command still requires confirmation. The exit conditions above apply. The bridge ignores text command syntax while forwarding binary data.

During one-way `hf bridge rx` monitoring on the lab build the host can send `hf bridge stop\r` to return to the console. Other input never reaches HF. Wait for `OK HF BRIDGE CLOSED` and the prompt before starting another session. The public [HF6853 receiver](../hf685x/dumper/listen.py) is passive and sends no exit command.

## SMS storage boundaries

Drafts use 112 factory-format slots at `0xD7000–0xDDFFF`. At capacity the UI displays `DRAFTS FULL`. Preset deletion rewrites only `0xD6000–0xD6FFF` and preserves the order of surviving presets. Drafts written into the inbox area by older firmware remain there. Their recoverability depends on the actual NOR contents.

Writes are verified by readback. Retry failed writes when prompted. Pending preset changes live in RAM, so power loss during deletion may lose that sector’s presets. Hardware validation of interrupted writes remains pending.

## Factory channels and analog reception

| Factory addresses | Behavior |
| --- | --- |
| `0x08010A50`, `0x080123E8` | 48-byte slots. Channels start at SPI NOR `0x4000` and VFO at `0x1C000`. The top two bits of byte 0 select the mode. Little-endian RX and TX frequencies at `+5` and `+9` use 10 Hz units. |
| `0x08012394`, `0x08010F14`, `0x08004014` | Check calibration marker `0x9A` at SPI NOR `0x0000` then `0x1000`. Load band data including frequency offset and squelch. If both copies are unusable, fall back to the fields corresponding to factory image address `0x08023FDC`. |
| `0x0801D860`, `0x08004214`, `0x08004078` | Switch the analog path, initialize the BK4819, then set frequency, filters and squelch. A failed frequency register readback leaves audio muted and displays an error. |
| `0x08003814`, `0x080038D0`, `0x08008DE8` | Read RX/TX tones at channel offsets `+13` and `+15`, configure BK4819 CTCSS or DCS and read the detector result. |
| `0x0800457C`, `0x080043A4`, `0x08014C82` | Read carrier and raw RSSI. Carrier, tone match and monitor control the speaker. |
| `0x080046C4`, `0x08004680`, `0x08004370` | Tune TX, apply factory wide/narrow deviation, microphone gain and PA tables, switch to TX and restore RX on PTT release. |
| `0x08005F7C`, `0x08012368` | Honor blocked TX bands, channel TX inhibit and timeout. The default development VFO limit is 60 seconds. |

Analog reception begins after the HF6853 startup command phase. FM also works after an HF6853 readiness timeout and module power-off. Module restart waits while FM owns the analog path. Leaving FM releases the path. With no valid battery reading, RX remains available but TX is blocked. Low voltage inhibits TX at 6.0 V and clears at 6.4 V.

FM transmission requires valid factory settings, PA calibration and frequency register readback. Scanning stays in receive mode. Physical PTT controls TX. Switching and actual power levels still need measurement. See the [BK4819 register table](https://alfaexploit.com/files/BK4819V3Registers_List_20201218.pdf).

## Experimental digital voice

Use [Web CPS](../web-cps/README.md#experimental-digital-voice) to install the single multimode baseband and program memory channels. An incompatible baseband blocks RX and TX. Set your ID or callsign, TX permission and permanent settings in CPS.

Press green or hold MENU at home for temporary changes on the active side. Edit RAN and target on NXDN or NAC and talkgroup on P25. Enter NAC in decimal on the radio and check the hex display. For example, 659 corresponds to 293 in CPS. D-STAR and M17 can switch between the programmed destination and a general call (CQCQCQ or @ALL). M17 also offers CAN. Select with the arrows and press MENU to edit. Use arrows or digits, `*` to erase a digit, MENU to apply or BACK to cancel.

## YSF DN

YSF DN memory channels support simplex and same-band repeater access. Repeater access still needs on-air verification. VFO, VW and WIRES-X are unavailable. The controller checks baseband capabilities. “No YSF support” means the channel cannot receive or transmit. A receive-only baseband blocks PTT.

Update the controller and [baseband](../hf685x/README.md#applying-a-binary-patch) separately. Each transmission carries your callsign and a stable five-character radio ID generated by the controller. Changing the callsign leaves this ID unchanged.

1. Set both frequencies, your callsign and RX/TX DG-ID in [Web CPS](../web-cps/README.md#ysf-dn--c4fm). RX 00 accepts all groups. For a repeater use its output as RX and input as TX. The home screen shows `YSF RPT` for a split channel. Releasing PTT returns to RX.
2. Select the channel and hold the four-dot MENU key to adjust DG-ID. Press MENU to confirm or BACK to cancel. Reloading the channel restores the saved values.
3. Enable TX and enter your callsign. Choose high (H), low (L), experimental ultra-low (U), or Follow Global. The channel TX timeout applies. Off disables the channel timer while loss of controller communication still stops transmission.

Older simplex-only basebands retain the 10-second limit and block high power. Split channels are RX-only with those basebands. Long high-power transmissions have not been tested on hardware.

## HF6853 behavior

The addresses and six startup frames below describe the factory V3.16 **controller** code and commands it sends to the baseband. The baseband application has its own [physical NOR offsets](../hf685x/README.md#flash-map).

The implementation follows the power and UART sequence observed on the normal boot path at `0x08007F14` in `dumper-restorer/factory/firmware.hex`. It preserves the original command bytes and payloads on USART3 at 115200 baud, 8N1. After the `0x1A` status byte reaches zero it sends the following frames in order. Readiness and response timeouts use nominal millisecond values of 3000, 1000 and 100 based on the factory counters. Actual factory timing still needs serial measurement.

| Factory call site | UART frame sent |
| --- | --- |
| `0x08007F60` | `68 25 01 01 95 C8 00 01 01 10` |
| `0x08007F68` | `68 57 01 01 86 A5 00 02 00 00 10` |
| `0x08007F6E` | `68 45 01 01 94 A8 00 01 02 10` |
| `0x08007F74` | `68 48 01 01 87 A5 00 01 0F 10` |
| `0x08007F7A` | `68 49 01 01 85 B3 00 02 01 00 10` |
| `0x08007F80` | `68 4C 01 01 95 A1 00 01 01 10` |

To cross-check the six frames, QEMU ran the original instructions from `0x08007F60` and captured frames at UART send entry `0x08006C8C`. GDB supplied the expected reply state. The frames matched the new test vectors. That test covered normal startup commands and checksums without a physical HF6853.

DMR configuration follows the UART order at `0x0801ADF6`. Contacts come from SPI NOR `0x5E000`, RX groups from `0xC6000` and settings from `0x2000` or backup `0x3000`. Command `0x5D` and the empty RX group `0x84` keep zero checksum fields and proceed after a reply or the factory timeout. Other regular configuration commands require a successful acknowledgment. PTT press and release follow `0x08006CF0` with the same contact payload and status fields `01` and `FF` respectively. The UI displays caller and target IDs. If the TX-end event fails to arrive after release, the firmware power-cycles the module and replays startup.

QEMU ran factory channel selection and PTT press/release with a simulated codeplug and replies. Thirteen configuration frames and two PTT frames serve as byte-for-byte test vectors, including the factory zero checksums. Simulation cannot validate over-the-air behavior or audio. The controller supports the update bridge described above. Low-power operation remains pending.

## Build and test

Release builds embed the release tag in the controller. Local builds use `git describe --tags --always --dirty` or `dev` when Git metadata is unavailable. Set `FW_VERSION` to override this value.

Run these commands in `firmware/`. Normal builds and tests do not require the factory HEX. The next section describes the additional files needed for local PTT packaging.

```sh
make
make test
make qemu-smoke
```

Install the Arm GNU Toolchain and Make. The first `make` fetches the two dependencies pinned in the Makefile from GitHub. For an offline build, point Make at unpacked source trees.

```sh
make FREERTOS=/path/to/FreeRTOS-Kernel AT32=/path/to/AT32F423_Firmware_Library
```

From the repository root, use `make -C firmware -j4 package` for incremental packaging. Make rebuilds objects affected by changed sources or included headers and reuses the rest. With unchanged inputs it reuses the package. For fast successive macOS builds, GNU Make 4 (`gmake`) avoids the one-second timestamp granularity of the bundled GNU Make 3.81.

The [FreeRTOS Kernel license](https://github.com/FreeRTOS/FreeRTOS-Kernel/blob/9b777ae5c5b8e9e456065a00294d1e5f5f9facf5/LICENSE.md) is MIT. The [AT32 SDK license](https://github.com/ArteryTek/AT32F423_Firmware_Library/blob/a60472b248c39034f111ac17e7b1286549594435/LICENSE) is Clear BSD. BSP files also carry [Artery copyright and usage notices](https://github.com/ArteryTek/AT32F423_Firmware_Library/blob/a60472b248c39034f111ac17e7b1286549594435/libraries/drivers/src/at32f423_gpio.c). Retain applicable upstream notices when distributing artifacts that include those dependencies.

- `make test` checks HF6853 startup frames, retries, error handling, V3.16 record parsing, scan timing, CTCSS/DCS detection, factory DCS encoding, CPS read/write boundaries, SMS write boundaries and retries. Host LCD tests check GBK addresses, bitmap orientation, clipping and large frequency rendering.
- `make qemu-smoke` requires QEMU and Python. It runs the radio state machine and production UI on a substitute Cortex‑M4F board. Coverage includes FM tuning, TX and tone squelch, DMR configuration, incoming calls and PTT release, direct numeric selection, key lock, carrier and TX indicators, PTT in menus, serial/CPS switching, live version replies, missing HF replies, DMR retries and SMS recovery.

`build/dmuv4r-dev.elf` includes debug symbols. `build/dmuv4r-dev.hex` includes addresses. Offset zero of `build/dmuv4r-dev-app.bin` maps to `0x08002800`. These outputs contain only the FreeRTOS application.

The first hardware test package placed the FreeRTOS app at `0x08002800`, retained the remaining factory application bytes including internal fonts and calibration fallback templates, and padded with zeros to 246 KiB. The host received acknowledgments for all 246 blocks. QEMU reached FreeRTOS `main` using the hardware bootloader and that package. Startup was confirmed on the radio. This test alone did not verify over-the-air performance or post-flash readback of protected regions.

The panel build with Chinese display, direct channel selection and indicators uses `build/dmuv4r-panel-ptt-app.bin` starting at `0x08002800`. The original fonts and calibration fallback templates were compared byte for byte. The bootloader writes via its application update path. Check contrast, physical keys and indicators on each new hardware revision.

## PTT packaging and flashing

**Release and local packages differ.** Web CPS embeds the standalone controller application from `make all` and zero-pads it to 246 KiB for PTT. This requires no factory HEX. The local `make package` and `flash.py` workflow below preserves some factory controller resources. Both write only the AT32 application area. Never select a baseband FM100B BIN as a controller image.

For local packaging, supply your own V3.16 factory HEX at `dumper-restorer/factory/firmware.hex`. Place your radio’s SPI NOR backup `spi-nor.bin` and manifest `spi-nor.json` under `dumper-restorer/radio-backup/`. Git ignores both directories and the generated PTT package. The package contains factory code and resources. Keep it local.

Only `flash` checks the SPI backup. For a verified 16 MiB backup, create `spi-nor.json` beside the BIN with three top-level fields. Set `file` to `spi-nor.bin`, `bytes` to the number `16777216` and `sha256` to the lowercase digest recorded at capture. Web CPS and the controller Dumper CLI store the size and digest under `files["spi-nor.bin"]` in `backup.json`. Keep that original manifest intact.

Build, package and verify from the repository root.

    make -C firmware package test qemu-smoke
    python3 -B firmware/tools/flash.py verify

`make package` builds the application and calls `tools/flash.py pack` to assemble a 246 KiB package. The script checks the V3.16 factory image, application address, vectors and build outputs. It preserves factory resources starting at `0x08023FDC`. For a custom build directory pass `--build DIR` before the subcommand.

Close serial monitors using the programming port. With the radio off, hold PTT while powering on. **Release PTT as soon as the green upgrade LED lights.** PTT shares PA12 with serial RX and holding it can interfere with reception. Replace the example device name before running the command.

    python3 -B firmware/tools/flash.py flash --port /dev/cu.usbserial-2010

### Reconnecting a programming cable on macOS

One PL2303 cable can bind to both AppleUSBPLCOM and PLCDCDriverData. It may appear as `/dev/cu.usbserial-2010` and `/dev/cu.PL2303-USBtoUART2010`. Actual names vary. If the Apple port works and no other device needs the Prolific driver, you can select “Deactivate Extension” in PL2303Serial. On the test Mac, re-enumeration then left only the Apple port. `/dev/tty.usbserial-2010` and `/dev/cu.usbserial-2010` refer to the same serial device. Use the latter for programming.

With the radio in PTT upgrade mode, test the three handshakes without erasing or writing.

    python3 -B firmware/tools/flash.py probe --port /dev/cu.usbserial-2010

`flash` and `probe` wait for idle before the first frame, discard residual bytes and flush the RX queue before each CONNECT. A single `ff` restarts the three-frame sequence, up to eight restarts. If no ACK has arrived and the script detects a repeated byte stream, handshake timeout or exhausted `ff` retries, it closes and reopens the port once.

If reopening fails in the same way, macOS gets one USB re-enumeration attempt for the PL2303 at the selected port (VID/PID `067b:2303`). The script uses clang from Apple Command Line Tools to compile `tools/pl2303_macos.c` temporarily. It checks both driver ports with lsof. The helper uses IOKit to locate the USB parent and verify the model, then checks USB location, device instance change and port path. It leaves the hub and drivers in place. Use `--no-usb-recovery` to disable this step.

After any handshake ACK, automatic port reopening and USB recovery are disabled. Unexpected single bytes, extra bytes after an ACK or persistent mixed traffic abort the operation. Erase and write steps are never automatically retried.

For a manual reconnect, close all serial monitors, browser serial sessions and other cable users. The command briefly disconnects every port on this cable without sending serial data. Never run it during flashing or codeplug programming.

    python3 -B firmware/tools/flash.py reconnect --port /dev/cu.usbserial-2010

Loss of power, a loose connector or refusal by the OS may still require unplugging the cable. Keep the first error and the device instance numbers before and after reconnection when troubleshooting.

### PTT write boundaries

`flash` checks the existing package against the current build and factory image, verifies the SPI NOR backup and manifest, then opens the port at 115200 baud, 8N1. After three consecutive handshake acknowledgments, the bootloader erases the fixed main controller application area `0x08002800–0x0803FFFF`. This protocol requires 246 sequential 1 KiB blocks even when only a few blocks changed. The host sends the next frame immediately after receiving `0x06` for erase or a write. Any error stops the transfer. The radio bootloader, AT32 boot memory and external SPI NOR lie outside this write path.

After `246/246`, power on normally and check startup. If the transfer fails or is interrupted after erase, return to PTT upgrade mode and rerun the same command from the first block.

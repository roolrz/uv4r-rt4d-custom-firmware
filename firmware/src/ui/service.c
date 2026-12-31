#include "ui.h"
#include "hf_trace.h"
#include "hf_bridge.h"
#include "build_version.h"
#include "task.h"

#include <string.h>

void set_service_uart(bool enabled)
{
    taskENTER_CRITICAL();
    board_service_uart_enable(enabled);
    taskEXIT_CRITICAL();
}

const char *dmr_state(const DmrStatus *status)
{
    static const char *const states[] = {
        [DMR_IDLE] = "STARTING",
        [DMR_STARTING] = "STARTING",
        [DMR_CONFIGURING] = "CONFIGURING",
        [DMR_LISTENING] = "LISTENING",
        [DMR_TX_BIAS] = "PA BIAS",
        [DMR_KEYING] = "KEYING",
        [DMR_TX] = "TRANSMITTING",
        [DMR_UNKEYING] = "RELEASING",
        [DMR_RETUNING] = "CONFIGURING",
        [DMR_LEAVING] = "LEAVING",
        [DMR_ERROR] = "HF6853 ERROR"
    };
    if (status->stream_unavailable) return "DV UNSUPPORTED";
    if (status->stream_rx_only && status->ptt_blocked) return "DV RX ONLY";
    if (status->repeater_failed) {
        return "RPT FAILED";
    }
    if (status->ptt_blocked) {
        return "TX BLOCKED";
    }
    if (status->phase == DMR_LISTENING) {
        if (status->call.state == HF_CALL_RX_START) {
            return "RECEIVING";
        }
        if (status->busy) {
            return "BUSY";
        }
    }
    return states[status->phase];
}

const char *fm_state(const FmSettings *settings, const FmStatus *status)
{
    if (!status->active || status->frequency_10hz != settings->frequency_10hz) {
        return "STARTING";
    }
    if (!status->valid) {
        return status->hf_aprs ? "APRS ERROR" : "BK4819 ERROR";
    }
    if (status->transmitting) {
        return "TRANSMITTING";
    }
    if (status->tx_blocked) {
        return "TX BLOCKED";
    }
    return status->audio ? (status->carrier ? "RECEIVING" : "MONITOR") :
           status->rf_carrier ? "TONE MUTED" : "LISTENING";
}

void write_radio_status(const RadioView *view, const FmSettings *fm_config, const FmStatus *fm,
                               const char *rf, Screen screen, uint32_t keys)
{
    Line line = {0};
    Hf6853Phase phase = radio_read_status().hf_phase;
    BatteryStatus battery = device_read_battery();
    const char *mode = packet_active_mode() >= APRS_POSITION ?
                       (radio_is_vfo(view->mode) ? "VFO-APRS" : "CH-APRS") :
                       view->mode == RADIO_VFO ? "VFO" :
                       view->mode == RADIO_VFO_DMR ? "VFO-DMR" :
                       view->mode == RADIO_MEMORY_FM ? "CH-FM" : view->mode == RADIO_MEMORY_YSF ? "CH-YSF" :
                       radio_is_stream(view->mode) ? stream_name(view->mode) : "CH-DMR";
    const char *hf = phase == HF6853_LISTEN ? "READY" : phase == HF6853_POWER_OFF ? "OFF" : "STARTING";
    uint32_t frequency = radio_hf_memory(view->mode) ? view->channel.stock.rx_10hz : fm_config->frequency_10hz;
    unsigned slot = radio_is_vfo(view->mode) ? 0u : view->slot + 1u;
    static const char *const pages[] = {
        "HOME", "MENU", "CHANNELS", "FM-SETTINGS", "SMS", "TOOLS", "DIAGNOSTICS", "CPS", "DETAILS", "ZONES",
        "DMR-SETTINGS", "DISPLAY", "DMR-DIRECTORY", "SAVE-CHANNEL", "CONSOLE", "PACKETS", "PROGRAM", "REPLY", "DV-SETTINGS"
    };
    line_text(&line, "DM-UV4R ");
    line_text(&line, mode);
    line_text(&line, " SLOT=");
    line_number(&line, slot);
    line_text(&line, " RX=");
    line_frequency(&line, frequency);
    line_text(&line, " MHZ PAGE=");
    line_text(&line, pages[screen]);
    line_text(&line, " HF=");
    line_text(&line, hf);
    line_text(&line, " RF=");
    line_text(&line, rf);
    if (!radio_is_hf(view->mode) && !fm->hf_aprs && fm->active && fm->frequency_10hz == frequency) {
        if (fm->valid) {
            line_text(&line, " RSSI=");
            line_number(&line, fm->rssi);
        } else {
            /* Both calibrated words, high register 0x39 then low 0x38. */
            line_text(&line, " SET=");
            for (int shift = 24; shift >= 0; shift -= 8)
                line_hex(&line, (uint8_t)(fm->expected_10hz >> shift));
            line_text(&line, " GOT=");
            for (int shift = 24; shift >= 0; shift -= 8)
                line_hex(&line, (uint8_t)(fm->readback_10hz >> shift));
        }
    }
    line_text(&line, " LED=");
    line_text(&line, board_led_pins());
    line_text(&line, " BAT=");
    if (battery.valid) {
        line_number(&line, battery.mv);
        line_text(&line, "mV");
    } else {
        line_text(&line, "NA");
    }
    if (keys) {
        line_text(&line, " KEY=");
        for (unsigned byte = 4; byte; --byte) {
            line_hex(&line, (uint8_t)(keys >> (8u * (byte - 1u))));
        }
    }
    line_text(&line, "\r\n");
    if (screen == SERIAL_CONSOLE) {
        board_service_uart_write((const uint8_t *)line.text, line.length);
    } else {
        board_status_write((const uint8_t *)line.text, line.length);
    }
}

void console_write(const char *text)
{
    board_service_uart_write((const uint8_t *)text, strlen(text));
}

bool console_input_ready(Console *console, uint32_t *previous_losses)
{
    uint32_t losses = board_service_rx_dropped();
    if (losses == *previous_losses) {
        return true;
    }
    *previous_losses = losses;
    board_service_rx_flush();
    console_input_lost(console);
    console_write("ERR UART input lost; send newline to resync\r\n> ");
    return false;
}

static unsigned console_slot(const char *word)
{
    unsigned slot = 0;
    while (*word >= '0' && *word <= '9' && slot <= STOCK_CHANNEL_COUNT) {
        slot = slot * 10u + (unsigned)(*word++ - '0');
    }
    return !*word && slot <= STOCK_CHANNEL_COUNT ? slot : 0u;
}

static bool console_frequency(const char *word, uint32_t *frequency)
{
    if (*word < '0' || *word > '9') {
        return false;
    }
    uint32_t whole = 0;
    while (*word >= '0' && *word <= '9' && whole < 1000u) {
        whole = whole * 10u + (unsigned)(*word++ - '0');
    }
    uint32_t value = whole * 100000u;
    if (*word == '.') {
        ++word;
        for (uint32_t place = 10000u; place && *word >= '0' && *word <= '9'; place /= 10u) {
            value += (unsigned)(*word++ - '0') * place;
        }
    }
    FmBand band;
    if (*word || !fm_band(value, &band)) {
        return false;
    }
    *frequency = value;
    return true;
}

static void console_channel_error(ChannelResult result)
{
    static const char *const messages[] = {
        [CHANNEL_EMPTY] = "ERR empty slot\r\n",
        [CHANNEL_UNSUPPORTED] = "ERR unsupported channel\r\n",
        [CHANNEL_UNSUPPORTED_AM] = "ERR AM demodulation unavailable\r\n",
        [CHANNEL_UNSUPPORTED_SSB] = "ERR SSB demodulation unavailable\r\n",
        [CHANNEL_READ_ERROR] = "ERR codeplug read failed\r\n"
    };
    console_write(messages[result]);
}

static void hf_trace_dump(void)
{
    HfTraceFrame *frame = ui_trace_frame();
    /* Bound each reply even if the modem streams continuously. */
    for (unsigned i = 0; i < 8 && hf_trace_read(frame); ++i) {
        Line line = {0};
        line_text(&line, "HF ");
        line_number(&line, frame->ms);
        line_text(&line, frame->outgoing ? " TX " : " RX ");
        for (unsigned j = 0; j < frame->size; ++j) {
            if (line.length + 4 >= sizeof line.text) {
                console_write(line.text);
                line.length = 0;
            }
            line_hex(&line, frame->bytes[j]);
        }
        line_text(&line, "\r\n");
        console_write(line.text);
    }
    Line end = {0};
    line_text(&end, "OK LOST=");
    line_number(&end, hf_trace_losses());
    line_text(&end, "\r\n");
    console_write(end.text);
}

static void hf_stats(void)
{
    RadioStatus radio = radio_read_status();
    const Hf6853Stats *stats = &radio.hf_stats;
    Line line = {0};
    line_text(&line, "OK VER=");
    if (stats->version_received) {
        for (unsigned i = 0; i < sizeof stats->version; ++i) {
            line_hex(&line, stats->version[i]);
        }
    } else {
        line_text(&line, "NA");
    }
    line_text(&line, " RX=");
    line_number(&line, stats->valid_frames);
    line_text(&line, " BAD=");
    line_number(&line, stats->invalid_frames);
    line_text(&line, " TIMEOUT=");
    line_number(&line, stats->timeouts);
    line_text(&line, " WRITE_ERR=");
    line_number(&line, stats->write_errors);
    line_text(&line, " DROP=");
    line_number(&line, radio.hf_dropped);
    line_text(&line, " LOST=");
    line_number(&line, hf_trace_losses());
    line_text(&line, "\r\n");
    console_write(line.text);
}

static void hf_command(Console *console, const RadioView *view, const char *op)
{
    if (!strcmp(op, "trace")) {
        hf_trace_dump();
    } else if (!strcmp(op, "clear")) {
        hf_trace_clear();
        console_write("OK trace cleared\r\n");
    } else if (!strcmp(op, "uart")) {
        BoardUartStats uart = board_hf_uart_stats();
        Line line = {0};
        line_text(&line, "OK ORE=");
        line_number(&line, uart.overrun);
        line_text(&line, " FE=");
        line_number(&line, uart.framing);
        line_text(&line, " NE=");
        line_number(&line, uart.noise);
        line_text(&line, " PE=");
        line_number(&line, uart.parity);
        line_text(&line, " FULL=");
        line_number(&line, uart.full);
        line_text(&line, " PEAK=");
        line_number(&line, uart.peak);
        line_text(&line, "\r\n");
        console_write(line.text);
    } else if (!strcmp(op, "stats")) {
        hf_stats();
    } else if (!strcmp(op, "off")) {
        console->hf_live = false;
        console_write("OK HF live off\r\n");
    } else if (!strcmp(op, "on")) {
        if (!radio_is_hf(view->mode)) {
            console_write("ERR select a digital channel first\r\n");
            return;
        }
        console->hf_live = true;
        console_write("OK HF live RX only\r\n");
    } else {
        HfControl action;
        if (!strcmp(op, "version")) {
            action = HF_VERSION;
        } else if (!strcmp(op, "quality")) {
            action = HF_QUALITY;
        } else if (!strcmp(op, "restart")) {
            action = HF_RESTART;
        } else {
            console_write("ERR unknown hf command\r\n");
            return;
        }
        console_write(console->hf_live && radio_hf_control(action) ?
                      "OK queued\r\n" : "ERR HF offline or busy\r\n");
    }
}

ConsoleResult console_command(Console *console, RadioView *view, const FmStatus *fm, const DmrStatus *dmr)
{
    if (packet_command(console->line)) return CONSOLE_CONTINUE;
    char *args[3];
    size_t count = console_split(console->line, args, sizeof args / sizeof args[0]);
    if (!count) {
        return CONSOLE_CONTINUE;
    }
    if (count == 1 && !strcmp(args[0], "help")) {
        console_write("hf on|off|stats|uart|trace|clear|version|quality|restart\r\n"
#ifdef HF_BRIDGE_LAB
                      "hf bridge lab (direct duplex) | hf bridge stop (RX only)\r\n"
#endif
                      "hf bridge probe|rx|flash (115200, hold MENU 2s to flash)\r\n"
                      "packet | mdc id HEX4 | aprs call CALL-SSID\r\n"
                      "aprs pos DDMM.mmN/DDDMM.mmE- | aprs msg CALL TEXT\r\n"
                      "help | version | status | lang [auto|zh|en] | led 13|14|off | swd [status|on|off] | exit\r\n"
                      "vfo set <MHz> | vfo fm|dmr | channel show|select|store <1-1024>\r\n"
                      "codeplug info | codeplug record <1-1024>\r\n");
    } else if (count <= 2 && !strcmp(args[0], "lang")) {
        if (count == 2) {
            if (!strcmp(args[1], "auto")) ui_i18n_set_pref(UI_LANG_PREF_AUTO);
            else if (!strcmp(args[1], "zh")) ui_i18n_set_pref(UI_LANG_PREF_ZH);
            else if (!strcmp(args[1], "en")) ui_i18n_set_pref(UI_LANG_PREF_EN);
            else {
                console_write("ERR usage: lang [auto|zh|en]\r\n");
                return CONSOLE_CONTINUE;
            }
            remember_selection(view);
        }
        Line reply = {0};
        line_text(&reply, "OK LANG=");
        line_text(&reply, ui_lang_code(ui_i18n_lang()));
        line_text(&reply, " PREF=");
        line_text(&reply, ui_lang_pref_code(ui_i18n_pref()));
        line_text(&reply, " ZH_FONT=");
        line_char(&reply, ui_i18n_zh_available() ? '1' : '0');
        line_text(&reply, "\r\n");
        console_write(reply.text);
    } else if (count == 3 && !strcmp(args[0], "hf") && !strcmp(args[1], "bridge")) {
        if (console->hf_live) console_write("ERR run hf off first\r\n");
        else if (!strcmp(args[2], "flash")) return CONSOLE_FLASH_REQUEST;
#ifdef HF_BRIDGE_LAB
        else if (!strcmp(args[2], "lab")) hf_bridge_lab();
        else if (!strcmp(args[2], "info")) console_write("OK HF LAB 1\r\n");
#endif
        else hf_bridge_read_only(args[2]);
    } else if (count == 2 && !strcmp(args[0], "hf")) {
        hf_command(console, view, args[1]);
    } else if (count == 1 && !strcmp(args[0], "version")) {
        uint8_t version[4];
        Line reply = {0};
        line_text(&reply, "OK FW=" FW_VERSION " HF=");
        if (radio_console_version(version)) {
            for (unsigned i = 0; i < sizeof version; ++i) line_hex(&reply, version[i]);
        } else {
            line_text(&reply, "NA");
        }
        line_text(&reply, "\r\n");
        console_write(reply.text);
    } else if (count == 1 && !strcmp(args[0], "status")) {
        const FmSettings *settings = fm_settings(view);
        const char *rf = radio_is_hf(view->mode) ? dmr_state(dmr) : fm_state(settings, fm);
        write_radio_status(view, settings, fm, rf, SERIAL_CONSOLE, 0);
        Line reply = {0};
        line_text(&reply, console->hf_live ? "OK RF=LIVE-RX UART_DROP=" : "OK RF=SERVICE-OFF UART_DROP=");
        line_number(&reply, board_service_rx_dropped());
        line_text(&reply, "\r\n");
        console_write(reply.text);
    } else if (count == 1 && !strcmp(args[0], "exit")) {
        console_write("OK bye\r\n");
        return CONSOLE_EXIT;
    } else if (count == 2 && !strcmp(args[0], "led")) {
        BoardRadioLed led;
        if (!strcmp(args[1], "13")) led = BOARD_LED_TX;
        else if (!strcmp(args[1], "14")) led = BOARD_LED_RX;
        else if (!strcmp(args[1], "off")) led = BOARD_LED_OFF;
        else {
            console_write("ERR led 13|14|off\r\n");
            return CONSOLE_CONTINUE;
        }
        console_write(!device_test_led(led) ? "ERR SWD or LED busy\r\n" :
                      led == BOARD_LED_TX ? "OK PA13 2s\r\n" :
                      led == BOARD_LED_RX ? "OK PA14 2s\r\n" : "OK off\r\n");
    } else if (count <= 2 && !strcmp(args[0], "swd")) {
        if (count == 2 && !strcmp(args[1], "on")) {
            device_set_swd(true);
        } else if (count == 2 && !strcmp(args[1], "off")) {
            device_set_swd(false);
        } else if (count == 2 && strcmp(args[1], "status")) {
            console_write("ERR usage: swd [status|on|off]\r\n");
            return CONSOLE_CONTINUE;
        }
        static const char *const modes[] = {"BOOT-WINDOW", "ATTACHED", "OFF", "MANUAL"};
        Line reply = {0};
        line_text(&reply, "OK SWD=");
        line_text(&reply, modes[device_swd_mode()]);
        line_text(&reply, " C_DEBUGEN=");
        line_char(&reply, board_swd_attached() ? '1' : '0');
        line_text(&reply, "\r\n");
        console_write(reply.text);
    } else if (count == 2 && !strcmp(args[0], "vfo") && (!strcmp(args[1], "fm") || !strcmp(args[1], "dmr"))) {
        bool dmr_mode = !strcmp(args[1], "dmr");
        console->hf_live = false;
        view->zone_active = false;
        view->vfo.scan = false;
        view->memory_scan = false;
        view->mode = dmr_mode ? RADIO_VFO_DMR : RADIO_VFO;
        if (dmr_mode) {
            sync_vfo_dmr(view);
        }
        console_write(dmr_mode ? "OK VFO DMR\r\n" : "OK VFO FM\r\n");
    } else if (count == 3 && !strcmp(args[0], "vfo") && !strcmp(args[1], "set")) {
        uint32_t frequency;
        if (console_frequency(args[2], &frequency)) {
            console->hf_live = false;
            if (!radio_is_vfo(view->mode)) {
                view->mode = RADIO_VFO;
            }
            view->zone_active = false;
            view->vfo.scan = false;
            view->memory_scan = false;
            view->vfo.frequency_10hz = frequency;
            view->vfo.tx_10hz = 0;
            if (view->mode == RADIO_VFO_DMR) {
                sync_vfo_dmr(view);
            }
            console_write("OK VFO updated\r\n");
        } else {
            console_write("ERR frequency outside supported VHF/UHF range\r\n");
        }
    } else if (count == 3 && !strcmp(args[0], "channel")) {
        unsigned slot = console_slot(args[2]);
        if (!slot) {
            console_write("ERR slot range 1-1024\r\n");
        } else if (!strcmp(args[1], "show")) {
            MemoryChannel channel;
            ChannelResult result = read_channel(slot - 1u, &channel);
            if (result == CHANNEL_READY) {
                Line reply = {0};
                line_text(&reply, "OK SLOT=");
                line_number(&reply, slot);
                line_char(&reply, ' ');
                line_text(&reply, channel.stock.mode >= STOCK_YSF ? stream_name(memory_mode(channel.stock.mode)) :
                          channel.stock.mode == STOCK_DMR ? "DMR" : "ANALOG");
                line_text(&reply, " RX=");
                line_frequency(&reply, channel.stock.rx_10hz);
                line_text(&reply, " TX=");
                line_frequency(&reply, channel.stock.tx_10hz);
                line_text(&reply, " MHz");
                if (channel.stock.mode == STOCK_YSF) {
                    line_text(&reply, " DN CALL=");
                    line_text(&reply, channel.stock.ysf.call);
                    line_text(&reply, " RXDG=");
                    line_number(&reply, channel.stock.ysf.rx_dg);
                    line_text(&reply, " TXDG=");
                    line_number(&reply, channel.stock.ysf.tx_dg);
                } else if (channel.stock.mode > STOCK_YSF) {
                    const DvSettings *dv = &channel.stock.dv;
                    if (channel.stock.mode != STOCK_DSTAR) {
                        line_char(&reply, ' ');
                        line_text(&reply, access_name(memory_mode(channel.stock.mode)));
                        line_char(&reply, '=');
                        if (channel.stock.mode == STOCK_P25) line_nac(&reply, dv->access);
                        else line_number(&reply, dv->access);
                    }
                    if (channel.stock.mode >= STOCK_DSTAR) {
                        line_text(&reply, " MY=");
                        line_text(&reply, dv->my);
                        line_text(&reply, " UR=");
                        line_text(&reply, dv->ur);
                    } else {
                        line_text(&reply, " ID=");
                        line_number(&reply, dv->source);
                        line_text(&reply, dv->individual ? " TO=" : " TG=");
                        line_number(&reply, dv->target);
                    }
                }
                if (channel.stock.mode >= STOCK_YSF && channel.stock.receive_only) line_text(&reply, " RXONLY");
                line_text(&reply, "\r\n");
                console_write(reply.text);
            } else {
                console_channel_error(result);
            }
        } else if (!strcmp(args[1], "select")) {
            ChannelResult result = select_channel(view, slot - 1u, false);
            if (result == CHANNEL_READY) {
                if (view->zone_active && channel_index(channel_list(view), slot - 1u) == view->zone.count) {
                    view->zone_active = false;
                }
                if (!radio_is_hf(view->mode)) {
                    console->hf_live = false;
                }
                view->memory_scan = false;
                console_write("OK channel selected\r\n");
            } else {
                console_channel_error(result);
            }
        } else if (!strcmp(args[1], "store")) {
            if (radio_is_hf(view->mode)) {
                console_write("ERR use an analog channel or VFO\r\n");
            } else if (fm_settings(view)->power == FM_POWER_ULTRA_LOW) {
                console_write("ERR select high or low power before storing\r\n");
            } else if (save_new_fm_channel(slot - 1u, fm_settings(view))) {
                console_write("OK stock channel saved\r\n");
                return CONSOLE_CHANNEL_STORED;
            } else {
                console_write("ERR slot occupied or NOR write failed\r\n");
            }
        } else {
            console_write("ERR usage: channel show|select|store <1-1024>\r\n");
        }
    } else if (count == 2 && !strcmp(args[0], "codeplug") && !strcmp(args[1], "info")) {
        console_write(ui_flash_id() ? "OK NOR present CH_BASE=0x4000 RECORD=48 SLOTS=1024\r\n" :
                                      "ERR NOR unavailable\r\n");
    } else if (count == 3 && !strcmp(args[0], "codeplug") && !strcmp(args[1], "record")) {
        unsigned slot = console_slot(args[2]);
        uint8_t data[STOCK_RECORD_SIZE];
        if (!slot) {
            console_write("ERR slot range 1-1024\r\n");
        } else if (read_stock(STOCK_CHANNEL_BASE + STOCK_RECORD_SIZE * (slot - 1u), data, sizeof data)) {
            Line reply = {0};
            line_text(&reply, "OK DATA=");
            for (unsigned i = 0; i < sizeof data; ++i) {
                line_hex(&reply, data[i]);
            }
            line_text(&reply, "\r\n");
            console_write(reply.text);
        } else {
            console_write("ERR codeplug read failed\r\n");
        }
    } else {
        console_write("ERR unknown command or arguments; use help\r\n");
    }
    return CONSOLE_CONTINUE;
}

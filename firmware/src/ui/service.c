#include "ui.h"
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
        return "BK4819 ERROR";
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
    const char *mode = view->mode == RADIO_VFO ? "VFO" : view->mode == RADIO_MEMORY_FM ? "CH-FM" : "CH-DMR";
    const char *hf = phase == HF6853_LISTEN ? "READY" : phase == HF6853_POWER_OFF ? "OFF" : "STARTING";
    uint32_t frequency = view->mode == RADIO_MEMORY_DMR ? view->channel.stock.rx_10hz : fm_config->frequency_10hz;
    unsigned slot = view->mode == RADIO_VFO ? 0u : view->slot + 1u;
    static const char *const pages[] = {
        "HOME", "MENU", "CHANNELS", "FM-SETTINGS", "SMS", "TOOLS", "DIAGNOSTICS", "CPS", "DETAILS", "ZONES",
        "DMR-SETTINGS", "DISPLAY", "DMR-DIRECTORY", "SAVE-CHANNEL", "CONSOLE"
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
    if (view->mode != RADIO_MEMORY_DMR && fm->active && fm->frequency_10hz == frequency) {
        line_text(&line, " RSSI=");
        line_number(&line, fm->rssi);
    }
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

ConsoleResult console_command(char *line, RadioView *view, const FmStatus *fm, const DmrStatus *dmr)
{
    char *args[3];
    size_t count = console_split(line, args, sizeof args / sizeof args[0]);
    if (!count) {
        return CONSOLE_CONTINUE;
    }
    if (count == 1 && !strcmp(args[0], "help")) {
        console_write("help | status | swd [status|on|off] | exit\r\n"
                      "vfo set <MHz> | channel show|select|store <1-1024>\r\n"
                      "codeplug info | codeplug record <1-1024>\r\n");
    } else if (count == 1 && !strcmp(args[0], "status")) {
        const FmSettings *settings = fm_settings(view);
        const char *rf = view->mode == RADIO_MEMORY_DMR ? dmr_state(dmr) : fm_state(settings, fm);
        write_radio_status(view, settings, fm, rf, SERIAL_CONSOLE, 0);
        Line reply = {0};
        line_text(&reply, "OK RF=SERVICE-OFF UART_DROP=");
        line_number(&reply, board_service_rx_dropped());
        line_text(&reply, "\r\n");
        console_write(reply.text);
    } else if (count == 1 && !strcmp(args[0], "exit")) {
        console_write("OK bye\r\n");
        return CONSOLE_EXIT;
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
    } else if (count == 3 && !strcmp(args[0], "vfo") && !strcmp(args[1], "set")) {
        uint32_t frequency;
        if (console_frequency(args[2], &frequency)) {
            view->mode = RADIO_VFO;
            view->zone_active = false;
            view->vfo.scan = false;
            view->memory_scan = false;
            view->vfo.frequency_10hz = frequency;
            view->vfo.tx_10hz = 0;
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
                line_text(&reply, channel.stock.mode == STOCK_DMR ? " DMR RX=" : " ANALOG RX=");
                line_frequency(&reply, channel.stock.rx_10hz);
                line_text(&reply, " TX=");
                line_frequency(&reply, channel.stock.tx_10hz);
                line_text(&reply, " MHz\r\n");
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
                view->memory_scan = false;
                console_write("OK channel selected\r\n");
            } else {
                console_channel_error(result);
            }
        } else if (!strcmp(args[1], "store")) {
            if (view->mode == RADIO_MEMORY_DMR) {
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

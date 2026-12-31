#include "ui.h"
#include <string.h>

void draw_line(unsigned y, Line *line)
{
    lcd_text(2, y, line->text);
    line->length = 0;
    line->text[0] = '\0';
}

void draw_header_bar(const char *title, unsigned page, unsigned pages)
{
    lcd_text(2, 0, title);
    if (pages > 1u) {
        Line pager = {0};
        line_number(&pager, page);
        line_char(&pager, '/');
        line_number(&pager, pages);
        if (lcd_text_width(title) + lcd_text_width(pager.text) <= 120) lcd_right_text(126, 0, pager.text);
    }
    lcd_rect(0, 15, 128, 1);
}

void draw_info(bool counters)
{
    Line line = {0};
    RadioStatus radio = radio_read_status();
    Hf6853Stats stats = radio.hf_stats;
    Hf6853Phase phase = radio.hf_phase;
    BatteryStatus battery = device_read_battery();
    draw_header_bar(counters ? TR(STR_DIAGNOSTICS_2) : TR(STR_DIAGNOSTICS_1), 1u, 1u);
    if (counters) {
        line_text(&line, "RX ");
        line_number(&line, stats.valid_frames);
        line_text(&line, " ERR ");
        line_number(&line, stats.invalid_frames);
        draw_line(16, &line);
        line_text(&line, "TO ");
        line_number(&line, stats.timeouts);
        line_text(&line, " DROP ");
        line_number(&line, radio.hf_dropped);
        draw_line(32, &line);
        line_text(&line, "VER ");
        if (stats.version_received) {
            for (unsigned i = 0; i < sizeof stats.version; ++i) {
                if (i) {
                    line_char(&line, '.');
                }
                /* Reconstructed builds use binary version components. Keep
                 * the factory display convention for its 0x32 suffix. */
                if (stats.version[0] == 2) line_number(&line, stats.version[i]);
                else line_hex(&line, stats.version[i]);
            }
        } else {
            line_text(&line, "--");
        }
    } else {
        const uint8_t *flash_id = ui_flash_id();
        line_text(&line, "NOR");
        for (unsigned i = 0; flash_id && i < 3; ++i) {
            line_char(&line, ' ');
            line_hex(&line, flash_id[i]);
        }
        if (!flash_id) {
            line_text(&line, " --");
        }
        draw_line(16, &line);
        lcd_text(2, 32, phase == HF6853_LISTEN ? TR(STR_HF_READY) :
                        phase == HF6853_POWER_OFF ? TR(STR_HF_OFF) : TR(STR_HF_STARTING));
        line_text(&line, "BAT ");
        if (battery.valid) {
            line_number(&line, battery.mv);
            line_text(&line, " mV");
        } else {
            line_text(&line, "--");
        }
    }
    draw_line(48, &line);
}

static void draw_list(const char *title, const char *const *items, unsigned count, unsigned cursor,
                      unsigned value_index, const char *value)
{
    unsigned pages = (count + LIST_ROWS - 1u) / LIST_ROWS;
    draw_header_bar(title, cursor / LIST_ROWS + 1u, pages);
    unsigned start = (cursor / LIST_ROWS) * LIST_ROWS;
    for (unsigned i = 0; i < LIST_ROWS && start + i < count; ++i) {
        unsigned y = 16u * (i + 1u);
        lcd_text(4, y, items[start + i]);
        if (value && start + i == value_index) lcd_right_text(126, y, value);
        if (start + i == cursor) {
            lcd_highlight(y);
        }
    }
}

static void draw_menu_icon(unsigned x, unsigned y, MenuItem item)
{
    static const uint32_t icons[MENU_ITEM_COUNT][24] = {
        [MENU_CONTACTS] = {
            0x000000u, 0x000000u, 0x007e00u, 0x00ff00u, 0x01c380u, 0x018180u,
            0x018180u, 0x018180u, 0x01c380u, 0x00ff00u, 0x007e00u, 0x000000u,
            0x03ffc0u, 0x0ffff0u, 0x1e0078u, 0x38001cu, 0x30000cu, 0x70000eu,
            0x600006u, 0x600006u, 0x7ffffeu, 0x3ffffcu, 0x000000u, 0x000000u,
        },
        [MENU_ZONES] = {
            0x000000u, 0x000000u, 0x000000u, 0x3fc000u, 0x7fe000u, 0x603000u,
            0x601ffcu, 0x600006u, 0x7ffffeu, 0x600006u, 0x600006u, 0x600006u,
            0x600006u, 0x600006u, 0x600006u, 0x600006u, 0x600006u, 0x600006u,
            0x600006u, 0x7ffffeu, 0x3ffffcu, 0x000000u, 0x000000u, 0x000000u,
        },
        [MENU_CHANNELS] = {
            0x000000u, 0x000000u, 0x3ffffcu, 0x400002u, 0x400002u, 0x4e7ff2u,
            0x4e7ff2u, 0x4e7ff2u, 0x400002u, 0x400002u, 0x4e7ff2u, 0x4e7ff2u,
            0x4e7ff2u, 0x400002u, 0x400002u, 0x4e7ff2u, 0x4e7ff2u, 0x4e7ff2u,
            0x400002u, 0x400002u, 0x400002u, 0x3ffffcu, 0x000000u, 0x000000u,
        },
        [MENU_MESSAGES] = {
            0x000000u, 0x000000u, 0x000000u, 0x3ffffcu, 0x7ffffeu, 0x70000eu,
            0x78001eu, 0x6c0036u, 0x660066u, 0x6300c6u, 0x618186u, 0x60c306u,
            0x606606u, 0x603c06u, 0x601806u, 0x600006u, 0x600006u, 0x600006u,
            0x600006u, 0x7ffffeu, 0x3ffffcu, 0x000000u, 0x000000u, 0x000000u,
        },
        [MENU_CALL_LOG] = {
            0x000000u, 0x01ff80u, 0x07ffe0u, 0x0e0070u, 0x180018u, 0x30180cu,
            0x30180cu, 0x601806u, 0x601806u, 0x601806u, 0x601806u, 0x601f06u,
            0x600fc6u, 0x6001e6u, 0x600066u, 0x600006u, 0x600006u, 0x30000cu,
            0x30000cu, 0x180018u, 0x0e0070u, 0x07ffe0u, 0x01ff80u, 0x000000u,
        },
        [MENU_PROGRAM] = {
            0x000000u, 0x000000u, 0x03c000u, 0x07e000u, 0x3c3ffcu, 0x3c3ffcu,
            0x07e000u, 0x03c000u, 0x000000u, 0x0003c0u, 0x0007e0u, 0x3ffc3cu,
            0x3ffc3cu, 0x0007e0u, 0x0003c0u, 0x000000u, 0x00f000u, 0x01f800u,
            0x3f0ffcu, 0x3f0ffcu, 0x01f800u, 0x00f000u, 0x000000u, 0x000000u,
        },
        [MENU_SETTINGS] = {
            0x000000u, 0x003c00u, 0x003c00u, 0x0e3c70u, 0x1f7ef8u, 0x1ffff8u,
            0x0ffff0u, 0x0781e0u, 0x0e0070u, 0x0c0030u, 0x7c003eu, 0x78001eu,
            0x78001eu, 0x7c003eu, 0x0c0030u, 0x0e0070u, 0x0781e0u, 0x0ffff0u,
            0x1ffff8u, 0x1f7ef8u, 0x0e3c70u, 0x003c00u, 0x003c00u, 0x000000u,
        },
    };
    if (item >= MENU_ITEM_COUNT) {
        return;
    }
    for (unsigned row = 0; row < 24u; ++row) {
        uint32_t bits = icons[item][row];
        for (unsigned col = 0; col < 24u; ++col) {
            if (bits & (0x800000u >> col)) {
                lcd_rect(x + col, y + row, 1, 1);
            }
        }
    }
}

static void draw_menu_chevron(unsigned x, unsigned y, bool right)
{
    for (unsigned row = 0; row < 10u; ++row) {
        unsigned dist = row < 5u ? 4u - row : row - 5u;
        unsigned col = right ? 4u - dist : dist;
        lcd_rect(x + col, y + row, 2, 1);
    }
}

unsigned menu_item_count(RadioMode mode)
{
    return radio_is_stream(mode) ? 4u : 7u;
}

MenuItem menu_item_at(RadioMode mode, unsigned index)
{
    if (radio_is_stream(mode)) {
        static const MenuItem stream[] = {MENU_PROGRAM, MENU_ZONES, MENU_CHANNELS, MENU_SETTINGS};
        return stream[index < 4u ? index : 0u];
    }
    static const MenuItem items[7] = {
        MENU_CONTACTS, MENU_ZONES, MENU_CHANNELS, MENU_MESSAGES,
        MENU_CALL_LOG, MENU_PROGRAM, MENU_SETTINGS
    };
    return items[index < 7u ? index : 0u];
}

static const char *program_title(RadioMode mode, PacketMode packet_mode)
{
    if (!radio_is_hf(mode) && packet_mode >= APRS_POSITION) return TR(STR_PROGRAM_APRS);
    if (radio_is_stream(mode)) return mode == RADIO_MEMORY_YSF ? "YSF DN" : stream_name(mode);
    return radio_is_dmr(mode) ? TR(STR_PROGRAM_DMR) : TR(STR_PROGRAM_FM);
}

void draw_menu(unsigned cursor, RadioMode mode, PacketMode packet_mode)
{
    unsigned count = menu_item_count(mode);
    if (cursor >= count) {
        cursor = 0;
    }
    MenuItem item = menu_item_at(mode, cursor);
    const char *label = "";
    switch (item) {
    case MENU_CONTACTS: label = TR(STR_CONTACTS); break;
    case MENU_ZONES: label = TR(STR_ZONES); break;
    case MENU_CHANNELS: label = TR(STR_CHANNELS); break;
    case MENU_MESSAGES: label = TR(STR_MESSAGES); break;
    case MENU_CALL_LOG:
        label = radio_is_dmr(mode) ? TR(STR_CALL_LOG_DMR) :
                packet_mode >= APRS_POSITION ? TR(STR_CALL_LOG_APRS) : TR(STR_CALL_LOG_MDC);
        break;
    case MENU_PROGRAM: label = program_title(mode, packet_mode); break;
    case MENU_SETTINGS: label = TR(STR_SETTINGS); break;
    default: break;
    }
    draw_header_bar(TR(STR_MENU), cursor + 1u, count);
    draw_menu_chevron(12, 26, false);
    draw_menu_icon(52, 19, item);
    draw_menu_chevron(110, 26, true);
    lcd_centered_text(47, 16, label);
}

unsigned program_item_count(RadioMode mode, PacketMode packet_mode)
{
    if (mode==RADIO_MEMORY_FM && packet_mode>=APRS_POSITION) return 3u;
    if (radio_hf_memory(mode)) return 2u;
    if (mode == RADIO_VFO_DMR) return 3u;
    return mode == RADIO_VFO ? 6u : 5u;
}

void draw_program(unsigned cursor, RadioMode mode, PacketMode packet_mode, const char *notice)
{
    if (mode==RADIO_MEMORY_FM && packet_mode>=APRS_POSITION) {
        const char *const items[] = {TR(STR_SETTINGS), TR(STR_DATA_MODE), TR(STR_RADIO_INFO)};
        draw_list(notice ? notice : program_title(mode, packet_mode), items, 3u, cursor, 0, NULL);
        return;
    }
    if (radio_hf_memory(mode)) {
        const char *const items[] = {radio_is_stream(mode) ? access_name(mode) : TR(STR_DMR_SETTINGS), TR(STR_RADIO_INFO)};
        draw_list(notice ? notice : program_title(mode, packet_mode), items, 2u, cursor, 0, NULL);
        return;
    }
    if (mode == RADIO_VFO_DMR) {
        const char *const items[] = {TR(STR_SWITCH_TO_FM), TR(STR_DMR_SETTINGS), TR(STR_RADIO_INFO)};
        draw_list(notice ? notice : program_title(mode, packet_mode), items, 3u, cursor, 0, NULL);
        return;
    }
    const char *const items[] = {
        TR(STR_SWITCH_TO_DMR), TR(STR_FM_SETTINGS), TR(STR_SIGNALING),
        TR(STR_SAVE_VFO), TR(STR_SAVE_AS_CHANNEL), TR(STR_RADIO_INFO)
    };
    unsigned first = mode == RADIO_VFO ? 0u : 1u;
    draw_list(notice ? notice : program_title(mode, packet_mode), items + first,
              program_item_count(mode, packet_mode), cursor, 2u - first, signaling_name(packet_mode));
}

void draw_tools(unsigned cursor, bool led_enabled, const char *notice)
{
    const char *const items[TOOL_COUNT] = {
        [TOOL_DISPLAY] = TR(STR_DISPLAY_AND_KEYS),
        [TOOL_POWER] = TR(STR_GLOBAL_POWER),
        [TOOL_LED] = led_enabled ? TR(STR_LED_ON) : TR(STR_LED_OFF),
        [TOOL_DIAGNOSTICS] = TR(STR_DIAGNOSTICS),
        [TOOL_CONSOLE] = TR(STR_SERIAL_CONSOLE),
        [TOOL_CPS] = TR(STR_PC_PROGRAMMING)
    };
    draw_list(notice ? notice : TR(STR_SETTINGS), items, TOOL_COUNT, cursor, 0, NULL);
}

void draw_store_channel(const char *entry, const char *notice)
{
    draw_header_bar(TR(STR_SAVE_AS_CHANNEL), 1u, 1u);
    input_box(entry);
    lcd_text(2, 48, notice ? notice : TR(STR_ENTER_EMPTY_SLOT));
}

void draw_serial_console(bool ready, bool live)
{
    draw_header_bar(TR(STR_SERIAL_CONSOLE), 1u, 1u);
    lcd_text(2, 16, ready ? "115200 8N1" : TR(STR_WAITING_FOR_RADIO));
#ifdef HF_BRIDGE_LAB
    lcd_text(2, 32, live ? TR(STR_DMR_RX_ONLY) : ready ? "hf bridge lab" : TR(STR_TYPE_HELP));
#else
    lcd_text(2, 32, live ? TR(STR_DMR_RX_ONLY) : ready ? TR(STR_HF_SHORTCUT) : TR(STR_TYPE_HELP));
#endif
    lcd_text(2, 49, TR(STR_BACK_TO_EXIT));
}

void draw_channels(const RadioView *view, unsigned cursor, bool indexing, const char *notice)
{
    ChannelList list = channel_list(view);
    const char *title = notice ? notice : indexing ? TR(STR_READING_CHANNELS) :
                        view->zone_active && *view->zone.name ? view->zone.name : TR(STR_CHANNELS);
    if (!notice && !indexing && lcd_text_width(title) > 98u) title = TR(STR_CHANNELS);
    draw_header_bar(title, 1u, 1u);
    if (!list.count) {
        if (!indexing) {
            lcd_text(2, 16, ui_flash_id() ? TR(STR_NO_USABLE_CHANNELS) : TR(STR_NO_CODEPLUG));
        }
        return;
    }
    Line line = {0};
    unsigned start = cursor / LIST_ROWS * LIST_ROWS;
    for (unsigned i = 0; i < LIST_ROWS && start + i < list.count; ++i) {
        unsigned index = start + i;
        unsigned y = 16u * (i + 1u);
        unsigned slot = list.slots[index];
        MemoryChannel channel;
        line_slot(&line, slot + 1u);
        draw_line(y, &line);
        if (read_channel(slot, &channel) == CHANNEL_READY) {
            if (index == cursor && !notice && !indexing) {
                lcd_right_text(126, 0, channel.stock.mode >= STOCK_YSF ? stream_name(memory_mode(channel.stock.mode)) : channel.stock.mode == STOCK_DMR ? "DMR" : channel_signal(slot));
            }
            const char *name = *channel.name ? channel.name : TR(STR_UNNAMED);
            if (lcd_text_width(name) > 91u) {
                /* Channel names use GBK. Leave space for an explicit truncation mark. */
                unsigned n = 0;
                while (name[n]) {
                    unsigned next = n + ((uint8_t)name[n] >= 0x81 && name[n+1] ? 2u : 1u);
                    if (next > 12u) break;
                    n = next;
                }
                memcpy(line.text, name, n);
                line.text[n] = '~';
                line.text[n+1] = 0;
                name = line.text;
            }
            lcd_text(34, y, name);
        }
        if (index == cursor) {
            lcd_highlight(y);
        }
    }
}

void draw_zones(unsigned cursor, const char *notice)
{
    unsigned count = indexed_zone_count() + 1u;
    unsigned pages = (count + LIST_ROWS - 1u) / LIST_ROWS;
    draw_header_bar(notice ? notice : TR(STR_ZONES), cursor / LIST_ROWS + 1u, pages);
    unsigned start = cursor / LIST_ROWS * LIST_ROWS;
    for (unsigned i = 0; i < LIST_ROWS && start + i < count; ++i) {
        unsigned index = start + i;
        unsigned y = 16u * (i + 1u);
        if (index == 0) {
            lcd_text(4, y, TR(STR_ALL_CHANNELS));
        } else {
            const char *name = indexed_zone_name(index - 1u);
            if (name) {
                lcd_text(4, y, *name ? name : TR(STR_UNNAMED_ZONE));
            }
        }
        if (index == cursor) {
            lcd_highlight(y);
        }
    }
}

void draw_details(RadioView *view)
{
    Line line = {0};
    const FmSettings *settings = fm_settings(view);
    bool digital = radio_is_hf(view->mode);
    const DmrProfile *profile = digital ? active_dmr_profile(view) : NULL;
    uint32_t rx = digital ? profile->channel.rx_10hz : settings->frequency_10hz;
    uint32_t tx = digital ? profile->channel.tx_10hz : settings->tx_10hz;
    draw_header_bar(TR(STR_RADIO_INFO), 1u, 1u);
    line_text(&line, "RX ");
    line_frequency(&line, rx);
    draw_line(16, &line);
    line_text(&line, "TX ");
    line_frequency(&line, tx ? tx : rx);
    draw_line(32, &line);
    if (view->mode == RADIO_MEMORY_YSF) {
        line_text(&line, profile->tx_permitted ? "DN CQ " : "RX ");
        line_text(&line, profile->channel.ysf.call);
    } else if (radio_is_stream(view->mode)) {
        const DvSettings *dv = &profile->channel.dv;
        line_text(&line, profile->tx_permitted ? "MY " : "RX ");
        if (view->mode == RADIO_MEMORY_DSTAR || view->mode == RADIO_MEMORY_M17)
            line_text(&line, dv->my);
        else line_number(&line, dv->source);
    } else if (digital) {
        line_text(&line, "CC ");
        line_number(&line, profile->channel.color_code);
        line_text(&line, " TS ");
        line_number(&line, profile->channel.time_slot);
    } else {
        line_tone(&line, settings->rx_tone);
        line_text(&line, " / ");
        line_tone(&line, settings->tx_tone);
    }
    draw_line(48, &line);
}

void draw_cps(bool ready, bool restart, const Cps *cps)
{
    Line line = {0};
    draw_header_bar(TR(STR_PC_PROGRAMMING), 1u, 1u);
    lcd_text(2, 16, "115200 8N1");
    lcd_text(2, 32, restart ? TR(STR_RESTART_RADIO) :
                     !ready ? TR(STR_STOPPING_RADIO) :
                     cps->connected ? TR(STR_CONNECTED) : TR(STR_READY));
    line_text(&line, "R");
    line_number(&line, cps->blocks_read);
    line_text(&line, " W");
    line_number(&line, cps->sectors_written);
    line_text(&line, " E");
    line_number(&line, cps->errors);
    draw_line(48, &line);
}

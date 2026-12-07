#include "ui.h"

void draw_line(unsigned y, Line *line)
{
    lcd_text(2, y, line->text);
    line->length = 0;
    line->text[0] = '\0';
}

void draw_info(bool counters)
{
    Line line = {0};
    RadioStatus radio = radio_read_status();
    Hf6853Stats stats = radio.hf_stats;
    Hf6853Phase phase = radio.hf_phase;
    BatteryStatus battery = device_read_battery();
    lcd_text(2, 0, counters ? LABEL("诊断 2/2", "DIAGNOSTICS 2/2") :
                             LABEL("诊断 1/2", "DIAGNOSTICS 1/2"));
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
                line_hex(&line, stats.version[i]);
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
        lcd_text(2, 32, phase == HF6853_LISTEN ? "HF6853 READY" :
                        phase == HF6853_POWER_OFF ? "HF6853 OFF" : "HF6853 STARTING");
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

static void draw_battery(void)
{
    BatteryStatus battery = device_read_battery();
    lcd_rect(106, 3, 19, 1);
    lcd_rect(106, 12, 19, 1);
    lcd_rect(106, 4, 1, 8);
    lcd_rect(124, 4, 1, 8);
    lcd_rect(125, 6, 2, 4);
    if (!battery.valid) {
        lcd_rect(113, 7, 5, 1);
        return;
    }
    static const uint16_t levels[] = {6200, 6800, 7250, 7700};
    for (unsigned i = 0; i < 4 && battery.mv >= levels[i]; ++i) {
        lcd_rect(108 + 4u * i, 5, 3, 6);
    }
}

static void draw_signal_bars(unsigned bars)
{
    for (unsigned i = 0; i < 5; ++i) {
        unsigned height = 3u + 2u * i;
        bool lit = i < bars;
        lcd_rect(66u + i * 6u, lit ? 13u - height : 12u, 4, lit ? height : 1u);
    }
}

static void draw_signal(const FmStatus *fm)
{
    /* Relative BK4819 REG67 levels. These are not calibrated dBm or S units. */
    static const uint16_t thresholds[] = {40, 88, 152, 200, 264};
    unsigned bars = 0;
    while (fm->valid && bars < 5 && fm->rssi >= thresholds[bars]) {
        ++bars;
    }
    draw_signal_bars(bars);
}

static const char *home_state(RadioView *view, const FmStatus *fm, const DmrStatus *dmr)
{
    FmSettings *settings = fm_settings(view);
    if (view->mode == RADIO_MEMORY_DMR) {
        if (dmr->ptt_blocked) return LABEL("禁止发射", "TX BLOCKED");
        switch (dmr->phase) {
        case DMR_ERROR: return LABEL("按星键重试", "* RETRY DMR");
        case DMR_KEYING: return LABEL("呼叫中", "KEYING");
        case DMR_TX: return LABEL("发射", "TX");
        case DMR_LISTENING:
            if (dmr->call.state == 0x60) return LABEL("接收", "RX");
            if (dmr->busy) return LABEL("忙", "BUSY");
            return view->memory_dmr.tx_permitted ? LABEL("守候", "STANDBY") : LABEL("仅接收", "RX ONLY");
        case DMR_IDLE:
        case DMR_STARTING:
        case DMR_RETUNING:
        case DMR_CONFIGURING: return LABEL("启动数字", "STARTING DMR");
        default: return LABEL("切换中", "SWITCHING");
        }
    }
    if (!fm->active || fm->frequency_10hz != settings->frequency_10hz) return LABEL("调谐中", "TUNING");
    if (!fm->valid) return LABEL("射频异常", "RF ERROR");
    if (fm->transmitting) return LABEL("发射", "TX");
    if (fm->tx_blocked) return LABEL("禁止发射", "TX BLOCKED");
    if (fm->carrier) return LABEL("接收", "RX");
    if (fm->audio) return LABEL("监听", "MONITOR");
    if (fm->rf_carrier) return LABEL("亚音不符", "TONE MUTED");
    if (settings->receive_only) return LABEL("仅接收", "RX ONLY");
    return LABEL("守候", "STANDBY");
}

void draw_home(RadioView *view, const FmStatus *fm, const DmrStatus *dmr,
                      const char *entry, const char *notice, bool locked)
{
    Line line = {0};
    bool vfo = view->mode == RADIO_VFO;
    bool digital = view->mode == RADIO_MEMORY_DMR;
    FmSettings *settings = fm_settings(view);
    line_char(&line, view->side ? 'B' : 'A');
    if (vfo) {
        line_text(&line, " FM VFO");
    } else {
        line_text(&line, digital ? " DMR" : " FM");
        line_slot(&line, view->slot + 1u);
    }
    draw_line(0, &line);
    if (!digital) {
        draw_signal(fm->frequency_10hz == settings->frequency_10hz && !fm->transmitting ? fm : &(FmStatus){0});
    } else if (dmr->quality_valid) {
        unsigned level = dmr->quality > 21u ? (dmr->quality - 21u) / 2u : 0u;
        draw_signal_bars(level >= 18u ? 5u : (level * 5u + 17u) / 18u);
    } else {
        lcd_text(66, 0, dmr->phase == DMR_TX ? "TX" : dmr->busy ? "BUSY" : "--");
    }
    draw_battery();

    if (*entry) {
        lcd_frequency(4, 14, entry);
        lcd_text(2, 34, vfo ? LABEL("输入频率 MHz", "FREQUENCY MHz") : LABEL("输入信道号", "CHANNEL NUMBER"));
    } else if (vfo) {
        uint32_t frequency = settings->frequency_10hz;
        if (fm->transmitting && fm->frequency_10hz == frequency && settings->tx_10hz) {
            frequency = settings->tx_10hz;
        }
        line_frequency(&line, frequency);
        lcd_frequency(4, 14, line.text);
        line = (Line){0};
        line_text(&line, LABEL("静噪 ", "SQL "));
        line_number(&line, settings->squelch);
        line_text(&line, "  ");
        line_step(&line, settings->step);
        draw_line(34, &line);
    } else {
        lcd_centered_text(16, 32, *view->channel.name ? view->channel.name : LABEL("未命名信道", "Unnamed channel"));
    }

    if (*entry) {
        lcd_text(2, 49, LABEL("确认 / 返回", "OK / BACK"));
    } else {
        lcd_text(2, 49, notice ? notice : home_state(view, fm, dmr));
        if (locked) {
            lcd_text(109, 49, LABEL("锁", "LK"));
        } else if (!notice && digital && dmr->phase == DMR_LISTENING && dmr->call.state == 0x60) {
            char id[DMR_ID_TEXT_SIZE];
            if (dmr->rx_slot) {
                lcd_text(33, 49, dmr->rx_slot == 1u ? "T1" : "T2");
            }
            dmr_id_text(id, dmr->call.source);
            lcd_text(58, 49, id);
        } else if (!notice && (settings->scan || view->memory_scan)) {
            lcd_text(92, 49, LABEL("扫描", "SCAN"));
        }
    }
}

static void draw_list(const char *title, const char *const *items, unsigned count, unsigned cursor)
{
    lcd_text(2, 0, title);
    unsigned start = (cursor / LIST_ROWS) * LIST_ROWS;
    for (unsigned i = 0; i < LIST_ROWS && start + i < count; ++i) {
        unsigned y = 16u * (i + 1u);
        lcd_text(4, y, items[start + i]);
        if (start + i == cursor) {
            lcd_highlight(y);
        }
    }
}

void draw_menu(unsigned cursor, RadioMode mode)
{
    const char *const items[] = {
        LABEL("信道列表", "Channels"), LABEL("收发信息", "Radio info"),
        mode == RADIO_MEMORY_DMR ? LABEL("数字设置", "DMR settings") : LABEL("模拟设置", "FM settings"),
        LABEL("短消息", "Messages"), LABEL("区域", "Zones"), LABEL("工具", "Tools")
    };
    draw_list(LABEL("菜单", "Menu"), items, MENU_COUNT, cursor);
}

void draw_tools(unsigned cursor, bool led_enabled, const char *notice)
{
    const char *const items[] = {
        led_enabled ? LABEL("指示灯 开", "LED On") : LABEL("指示灯 关", "LED Off"),
        LABEL("保存频率", "Save VFO"),
        LABEL("保存为新信道", "Save as channel"),
        LABEL("屏幕与按键", "Display and keys"),
        LABEL("诊断", "Diagnostics"), LABEL("串口调试", "Serial console"),
        LABEL("电脑写频", "PC programming"),
        LABEL("电脑备份", "PC backup")
    };
    draw_list(notice ? notice : LABEL("工具", "Tools"), items, TOOL_COUNT, cursor);
}

void draw_store_channel(const char *entry, const char *notice)
{
    lcd_text(2, 0, LABEL("保存为新信道", "Save as channel"));
    lcd_frequency(4, 14, *entry ? entry : "----");
    lcd_text(2, 34, LABEL("输入空槽号", "Enter empty slot"));
    lcd_text(2, 49, notice ? notice : LABEL("确认保存 返回取消", "OK save BACK undo"));
}

void draw_serial_console(bool ready)
{
    lcd_text(2, 0, LABEL("串口调试", "Serial console"));
    lcd_text(2, 16, ready ? "115200 8N1" : LABEL("等待射频停止", "Waiting for radio"));
    lcd_text(2, 32, LABEL("输入 help", "Type help"));
    lcd_text(2, 49, LABEL("返回键退出", "BACK to exit"));
}

void draw_channels(const RadioView *view, unsigned cursor, bool indexing, const char *notice)
{
    ChannelList list = channel_list(view);
    lcd_text(2, 0, notice ? notice : indexing ? LABEL("读取信道", "Reading channels") :
                        view->zone_active && *view->zone.name ? view->zone.name : LABEL("信道列表", "Channels"));
    if (!list.count) {
        if (!indexing) {
            lcd_text(2, 16, ui_flash_id() ? LABEL("无可用信道", "No usable channels") : "No codeplug");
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
            if (index == cursor) {
                lcd_text(103, 0, channel.stock.mode == STOCK_DMR ? "DMR" : "FM");
            }
            lcd_text(34, y, *channel.name ? channel.name : LABEL("未命名", "Unnamed"));
        }
        if (index == cursor) {
            lcd_highlight(y);
        }
    }
}

void draw_zones(unsigned cursor, const char *notice)
{
    lcd_text(2, 0, notice ? notice : LABEL("区域", "Zones"));
    unsigned start = cursor / LIST_ROWS * LIST_ROWS;
    for (unsigned i = 0; i < LIST_ROWS && start + i <= indexed_zone_count(); ++i) {
        unsigned index = start + i;
        unsigned y = 16u * (i + 1u);
        if (index == 0) {
            lcd_text(4, y, LABEL("全部信道", "All channels"));
        } else {
            const char *name = indexed_zone_name(index - 1u);
            if (name) {
                lcd_text(4, y, *name ? name : LABEL("未命名区域", "Unnamed zone"));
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
    bool digital = view->mode == RADIO_MEMORY_DMR;
    uint32_t rx = digital ? view->channel.stock.rx_10hz : settings->frequency_10hz;
    uint32_t tx = digital ? view->channel.stock.tx_10hz : settings->tx_10hz;
    lcd_text(2, 0, LABEL("收发信息", "Radio info"));
    line_text(&line, "RX ");
    line_frequency(&line, rx);
    draw_line(16, &line);
    line_text(&line, "TX ");
    line_frequency(&line, tx ? tx : rx);
    draw_line(32, &line);
    if (digital) {
        line_text(&line, "CC ");
        line_number(&line, view->channel.stock.color_code);
        line_text(&line, " TS ");
        line_number(&line, view->channel.stock.time_slot);
    } else {
        line_tone(&line, settings->rx_tone);
        line_text(&line, " / ");
        line_tone(&line, settings->tx_tone);
    }
    draw_line(48, &line);
}

void draw_cps(bool ready, bool writing, bool restart, const Cps *cps)
{
    Line line = {0};
    lcd_text(2, 0, writing ? LABEL("电脑写频", "PC programming") : LABEL("电脑备份", "PC backup"));
    lcd_text(2, 16, "115200 8N1");
    lcd_text(2, 32, restart ? LABEL("请重启电台", "Restart radio") :
                     !ready ? LABEL("停止收发中", "Stopping radio") :
                     cps->connected ? LABEL("已连接", "Connected") : LABEL("等待连接", "Ready"));
    line_text(&line, writing ? "WRITE " : "RX ");
    line_number(&line, writing ? cps->sectors_written : cps->blocks_read);
    line_text(&line, " ERR ");
    line_number(&line, cps->errors);
    draw_line(48, &line);
}

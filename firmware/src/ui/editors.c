#include "ui.h"

int key_digit(uint32_t pressed)
{
    static const uint32_t keys[] = {KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9};
    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; ++i) {
        if (pressed & keys[i]) {
            return (int)i;
        }
    }
    return -1;
}

unsigned move_selection(unsigned selected, unsigned count, uint32_t pressed)
{
    return (selected + (pressed & KEY_UP ? count - 1u : 1u)) % count;
}

void enter_digit(char entry[10], unsigned *count, unsigned digit, bool vfo)
{
    unsigned at = *count + (vfo && *count >= 3u);
    if (vfo && *count == 3u) {
        entry[3] = '.';
    }
    entry[at] = (char)('0' + digit);
    entry[at + 1u] = '\0';
    ++*count;
}

uint32_t parse_entry(const char *entry, unsigned base)
{
    uint32_t number = 0;
    for (const char *p = entry; *p; ++p) {
        if (*p != '.') {
            number = number * base + (uint32_t)(*p - '0');
        }
    }
    return number;
}

const char *channel_error(ChannelResult result)
{
    switch (result) {
    case CHANNEL_EMPTY: return LABEL("空信道", "Empty channel");
    case CHANNEL_UNSUPPORTED: return LABEL("信道配置不支持", "Unsupported channel");
    case CHANNEL_UNSUPPORTED_AM: return LABEL("AM 解调待实现", "AM unsupported");
    case CHANNEL_UNSUPPORTED_SSB: return LABEL("SSB 解调待实现", "SSB unsupported");
    case CHANNEL_READ_ERROR: return LABEL("读信道失败 请重试", "Channel read failed");
    case CHANNEL_READY: return NULL;
    }
    return NULL;
}

static const char *fm_field_label(unsigned field)
{
    const char *const names[] = {
        LABEL("步进", "Step"), LABEL("静噪", "Squelch"), LABEL("带宽", "Bandwidth"),
        LABEL("发射频率", "TX freq"), LABEL("接收亚音", "RX tone"), LABEL("发射亚音", "TX tone"),
        LABEL("功率", "Power"), LABEL("发射限时", "TX limit"), LABEL("繁忙禁发", "Busy lock"),
        LABEL("仅接收", "RX only")
    };
    return names[field];
}

static RadioTone fm_edit_tone(const FmSettings *settings, unsigned field)
{
    return field == FM_EDIT_RX_TONE ? settings->rx_tone : settings->tx_tone;
}

const char *fm_power_label(FmPower power)
{
    switch (power) {
    case FM_POWER_HIGH: return LABEL("高功率", "High power");
    case FM_POWER_ULTRA_LOW: return LABEL("超低功率", "Ultra low");
    default: return LABEL("低功率", "Low power");
    }
}

static unsigned fm_edit_value(const FmSettings *settings, unsigned field)
{
    switch (field) {
    case FM_EDIT_STEP: return settings->step;
    case FM_EDIT_SQL: return settings->squelch;
    case FM_EDIT_BW: return settings->narrow;
    case FM_EDIT_RX_TONE:
    case FM_EDIT_TX_TONE: return fm_edit_tone(settings, field).kind;
    case FM_EDIT_POWER: return settings->power;
    case FM_EDIT_LIMIT:
        return settings->tx_limit_ms <= 15000u ? settings->tx_limit_ms / 5000u :
                                                settings->tx_limit_ms / 15000u + 2u;
    case FM_EDIT_ADMIT: return settings->tx_admit > 2u ? 1u : settings->tx_admit;
    case FM_EDIT_RX_ONLY: return settings->receive_only;
    default: return 0;
    }
}

static void draw_fm_value(Line *line, const FmSettings *settings, unsigned field, const FmEditor *editor)
{
    unsigned value = editor->editing ? editor->value : fm_edit_value(settings, field);
    switch (field) {
    case FM_EDIT_STEP: line_step(line, value); break;
    case FM_EDIT_SQL: line_number(line, value); break;
    case FM_EDIT_BW: line_text(line, value ? LABEL("窄", "Narrow") : LABEL("宽", "Wide")); break;
    case FM_EDIT_TX_FREQ:
        if (editor->editing && editor->count) {
            line_text(line, editor->entry);
        } else if (settings->tx_10hz && settings->tx_10hz != settings->frequency_10hz) {
            line_frequency(line, settings->tx_10hz);
        } else {
            line_text(line, LABEL("同频", "Simplex"));
        }
        break;
    case FM_EDIT_RX_TONE:
    case FM_EDIT_TX_TONE:
        if (editor->editing) {
            const char *const types[] = {LABEL("无", "None"), "CTCSS", "DCS-N", "DCS-R"};
            line_text(line, types[value]);
            line_char(line, ' ');
            if (editor->count) {
                line_text(line, editor->entry);
            } else if (value && value == fm_edit_tone(settings, field).kind) {
                line_tone(line, fm_edit_tone(settings, field));
            }
        } else {
            line_tone(line, fm_edit_tone(settings, field));
        }
        break;
    case FM_EDIT_POWER: line_text(line, fm_power_label((FmPower)value)); break;
    case FM_EDIT_LIMIT:
        if (value) {
            line_number(line, stock_timeout_ms((uint8_t)value) / 1000u);
            line_char(line, 's');
        } else {
            line_text(line, LABEL("关", "Off"));
        }
        break;
    case FM_EDIT_ADMIT:
        line_text(line, value == 1 ? LABEL("有载波", "Carrier") : value == 2 ?
                        LABEL("亚音匹配", "Matched tone") : LABEL("关", "Off"));
        break;
    case FM_EDIT_RX_ONLY: line_text(line, value ? LABEL("开", "On") : LABEL("关", "Off")); break;
    }
}

static void draw_memory_power(const FmEditor *editor, bool digital)
{
    lcd_text(2, 0, editor->follow ? LABEL("全局用户功率", "Global power") :
                    digital ? LABEL("数字功率", "DMR power") : LABEL("信道功率", "Channel power"));
    lcd_text(2, 16, fm_power_label((FmPower)editor->value));
    lcd_text(2, 32, editor->follow ? LABEL("#改为信道独立", "# Use fixed") :
                                      LABEL("#改为跟随全局", "# Use global"));
    lcd_text(2, 49, editor->error ? editor->error :
                    editor->follow ? LABEL("确认影响所有跟随", "OK saves for all") :
                                     LABEL("确认保存 返回取消", "OK save BACK undo"));
}

static void memory_power_key(FmEditor *editor, RadioView *view, uint32_t pressed)
{
    editor->error = NULL;
    if (pressed & KEY_HASH) {
        editor->follow = !editor->follow;
        if (editor->follow) editor->value = user_power();
    } else if (pressed & (KEY_UP | KEY_DOWN)) {
        editor->value = move_selection(editor->value, FM_POWER_COUNT, pressed & KEY_UP ? KEY_DOWN : KEY_UP);
    } else if (pressed & KEY_MENU) {
        editor->error = save_power(view, editor->follow, (FmPower)editor->value);
        editor->editing = editor->error != NULL;
    }
}

void draw_fm_options(const RadioView *view, const FmEditor *editor)
{
    bool vfo = view->mode == RADIO_VFO;
    const FmSettings *settings = vfo ? &view->vfo : &view->memory_fm;
    if (!vfo && editor->editing && editor->cursor == FM_EDIT_POWER) {
        draw_memory_power(editor, false);
        return;
    }
    Line line = {0};
    unsigned selected = editor->cursor;
    if (editor->editing) {
        lcd_text(2, 0, fm_field_label(selected));
        draw_fm_value(&line, settings, selected, editor);
        draw_line(16, &line);
        if (selected == FM_EDIT_TX_FREQ) {
            lcd_text(2, 32, LABEL("输频率 0为同频", "Digits, 0 simplex"));
        } else if (selected == FM_EDIT_RX_TONE || selected == FM_EDIT_TX_TONE) {
            lcd_text(2, 32, editor->value == TONE_CTCSS ? LABEL("输入885为88.5", "885 for 88.5 Hz") :
                            editor->value >= TONE_DCS ? LABEL("三位DCS码", "3 octal digits") :
                                                        LABEL("上下选择类型", "Arrows set type"));
        } else if (selected == FM_EDIT_POWER && editor->value == FM_POWER_ULTRA_LOW) {
            lcd_text(2, 32, LABEL("输出功率待实测", "Output unmeasured"));
        }
        lcd_text(2, 48, editor->error ? editor->error : LABEL("确认保存 返回取消", "OK save BACK undo"));
        return;
    }
    lcd_text(2, 0, LABEL("模拟设置", "FM settings"));
    unsigned first = vfo ? 0u : 1u;
    unsigned start = first + ((selected - first) / LIST_ROWS) * LIST_ROWS;
    for (unsigned i = 0; i < LIST_ROWS && start + i < FM_EDIT_COUNT; ++i) {
        unsigned field = start + i;
        unsigned y = 16u * (i + 1u);
        if (field != FM_EDIT_POWER) {
            line_text(&line, fm_field_label(field));
            line_char(&line, ' ');
        }
        if (field == FM_EDIT_POWER && follows_user(view)) line_text(&line, LABEL("全局", "Global "));
        draw_fm_value(&line, settings, field, editor);
        draw_line(y, &line);
        if (field == selected) {
            lcd_highlight(y);
        }
    }
}

static bool fm_apply_edit(FmSettings *settings, FmEditor *editor)
{
    unsigned value = editor->value;
    switch (editor->cursor) {
    case FM_EDIT_STEP: settings->step = (uint8_t)value; break;
    case FM_EDIT_SQL: settings->squelch = (uint8_t)value; break;
    case FM_EDIT_BW: settings->narrow = value != 0; break;
    case FM_EDIT_TX_FREQ: {
        if (!editor->count) {
            return true;
        }
        uint32_t freq = parse_entry(editor->entry, 10);
        if (editor->count == 1 && freq == 0) {
            settings->tx_10hz = 0;
            return true;
        }
        for (unsigned i = editor->count; i < 8u; ++i) {
            freq *= 10u;
        }
        FmBand band;
        if (editor->count < 6 || !fm_band(freq, &band)) {
            editor->error = LABEL("频率需6至8位", "Use 6-8 digits");
            return false;
        }
        settings->tx_10hz = freq;
        break;
    }
    case FM_EDIT_RX_TONE:
    case FM_EDIT_TX_TONE: {
        RadioTone *tone = editor->cursor == FM_EDIT_RX_TONE ? &settings->rx_tone : &settings->tx_tone;
        if (value == TONE_NONE) {
            *tone = (RadioTone){0};
        } else if (editor->count || tone->kind != (ToneKind)value) {
            bool dcs = value >= TONE_DCS;
            if (dcs) {
                for (unsigned i = 0; i < editor->count; ++i) {
                    if (editor->entry[i] > '7') {
                        editor->error = LABEL("DCS只能用0至7", "DCS digits 0-7");
                        return false;
                    }
                }
            }
            RadioTone candidate = {.kind = (ToneKind)value,
                                   .value = (uint16_t)parse_entry(editor->entry, dcs ? 8 : 10),
                                   .alternate_word = tone->alternate_word};
            if (editor->count < 3 || (dcs && editor->count != 3) || !radio_tone_valid(candidate)) {
                editor->error = LABEL("亚音值无效", "Invalid tone");
                return false;
            }
            *tone = candidate;
        }
        break;
    }
    case FM_EDIT_POWER: settings->power = (FmPower)value; break;
    case FM_EDIT_LIMIT: settings->tx_limit_ms = stock_timeout_ms((uint8_t)value); break;
    case FM_EDIT_ADMIT: settings->tx_admit = (uint8_t)value; break;
    case FM_EDIT_RX_ONLY: settings->receive_only = value != 0; break;
    }
    return true;
}

bool handle_fm_editor(FmEditor *editor, RadioView *view, uint32_t pressed)
{
    FmSettings *settings = fm_settings(view);
    bool vfo = view->mode == RADIO_VFO;
    bool move = (pressed & (KEY_UP | KEY_DOWN)) != 0;
    unsigned field = editor->cursor;
    if (pressed & KEY_BACK) {
        if (!editor->editing) {
            return false;
        }
        editor->editing = false;
        return true;
    }
    if (!editor->editing) {
        unsigned first = vfo ? 0u : 1u;
        if (move) {
            editor->cursor = first + move_selection(field - first, FM_EDIT_COUNT - first, pressed);
        } else if (pressed & KEY_MENU) {
            editor->editing = true;
            editor->follow = follows_user(view);
            editor->value = fm_edit_value(settings, field);
            editor->entry[0] = '\0';
            editor->count = 0;
            editor->error = NULL;
        }
        return true;
    }

    if (!vfo && field == FM_EDIT_POWER) {
        memory_power_key(editor, view, pressed);
        return true;
    }
    int digit = key_digit(pressed);
    bool tone = field == FM_EDIT_RX_TONE || field == FM_EDIT_TX_TONE;
    if (pressed & KEY_MENU) {
        editor->editing = !fm_apply_edit(settings, editor);
    } else if (digit >= 0 && (field == FM_EDIT_TX_FREQ || (tone && editor->value))) {
        unsigned limit = field == FM_EDIT_TX_FREQ ? 8u : editor->value == TONE_CTCSS ? 4u : 3u;
        if (editor->count == limit) {
            editor->count = 0;
        }
        enter_digit(editor->entry, &editor->count, (unsigned)digit, field == FM_EDIT_TX_FREQ);
        editor->error = NULL;
    } else if (pressed & KEY_HASH) {
        editor->entry[0] = '\0';
        editor->count = 0;
        editor->error = NULL;
    } else if (move && field != FM_EDIT_TX_FREQ) {
        static const unsigned choices[FM_EDIT_COUNT] = {
            FM_STEP_COUNT, FM_SQL_MAX + 1u, 2, 0, 4, 4, FM_POWER_COUNT, 64, 3, 2
        };
        editor->value = move_selection(editor->value, choices[field], pressed & KEY_UP ? KEY_DOWN : KEY_UP);
        editor->entry[0] = '\0';
        editor->count = 0;
        editor->error = NULL;
    }
    return true;
}

void draw_display_options(const DisplaySettings *display)
{
    const char *const labels[] = {
        LABEL("背光亮度", "Brightness"), LABEL("背光时间", "Light time"),
        LABEL("对比度", "Contrast"), LABEL("自动锁键", "Auto lock")
    };
    lcd_text(2, 0, display->editing ? LABEL("确认保存 返回取消", "OK save BACK undo") :
                                     LABEL("屏幕与按键", "Display and keys"));
    unsigned start = display->cursor / LIST_ROWS * LIST_ROWS;
    Line line = {0};
    for (unsigned i = 0; i < LIST_ROWS && start + i < DISPLAY_COUNT; ++i) {
        unsigned field = start + i;
        unsigned value = display->editing && field == display->cursor ? display->value : display->values[field];
        line_text(&line, labels[field]);
        line_char(&line, ' ');
        if (field == DISPLAY_LIGHT_TIME || field == DISPLAY_AUTOLOCK) {
            if (value) {
                line_number(&line, stock_timeout_ms((uint8_t)value) / 1000u);
                line_char(&line, 's');
            } else if (field == DISPLAY_LIGHT_TIME) {
                line_text(&line, LABEL("常亮", "Always on"));
            } else {
                line_text(&line, LABEL("关", "Off"));
            }
        } else {
            line_number(&line, value);
        }
        unsigned y = 16u * (i + 1u);
        draw_line(y, &line);
        if (field == display->cursor) {
            lcd_highlight(y);
        }
    }
}

bool handle_display_options(DisplaySettings *display, uint32_t pressed)
{
    unsigned field = display->cursor;
    bool move = (pressed & (KEY_UP | KEY_DOWN)) != 0;
    if (!display->editing) {
        if (pressed & KEY_BACK) {
            return false;
        }
        if (move) {
            display->cursor = move_selection(field, DISPLAY_COUNT, pressed);
        } else if (pressed & KEY_MENU) {
            display->editing = true;
            display->value = display->values[field];
        }
    } else if (pressed & KEY_BACK) {
        display->editing = false;
        if (field == DISPLAY_CONTRAST) {
            lcd_set_contrast((uint8_t)display->values[field]);
        }
    } else if (pressed & KEY_MENU) {
        display->values[field] = display->value;
        display->editing = false;
    } else if (move) {
        static const unsigned choices[] = {5, 64, 51, 64};
        unsigned max = choices[field] - 1u;
        if ((pressed & KEY_UP) && display->value < max) {
            ++display->value;
        } else if ((pressed & KEY_DOWN) && display->value) {
            --display->value;
        }
        if (field == DISPLAY_CONTRAST) {
            lcd_set_contrast((uint8_t)display->value);
        }
    }
    return true;
}

static unsigned directory_storage_index(const DmrDirectory *dir, unsigned offset)
{
    return dir->calls ? (dir->log_head + DMR_LOG_COUNT - 1u - offset) % DMR_LOG_COUNT : offset;
}

bool directory_scan(DmrDirectory *dir)
{
    unsigned limit = dir->calls ? DMR_LOG_COUNT : DMR_CONTACT_COUNT;
    if (dir->scanned == limit) {
        return false;
    }
    bool changed = false;
    for (unsigned i = 0; i < 48 && dir->scanned < limit; ++i) {
        unsigned offset = dir->scanned++;
        unsigned index = directory_storage_index(dir, offset);
        DmrContact contact;
        DmrLogPeer peer;
        bool valid = dir->calls ? dmr_read_log_peer(read_stock, index, &peer) :
                                   dmr_read_contact(read_stock, index, &contact);
        if (valid) {
            dir->usable[offset / 8u] |= (uint8_t)(1u << (offset % 8u));
            ++dir->count;
            changed = true;
        }
    }
    return changed || (dir->scanned == limit && dir->count == 0);
}

static unsigned directory_row_index(const DmrDirectory *dir, unsigned row)
{
    for (unsigned offset = 0; offset < dir->scanned; ++offset) {
        if (dir->usable[offset / 8u] & (1u << (offset % 8u))) {
            if (row == 0) {
                return directory_storage_index(dir, offset);
            }
            --row;
        }
    }
    return dir->calls ? DMR_LOG_COUNT : DMR_CONTACT_COUNT;
}

void draw_dmr_directory(const DmrDirectory *dir, const char *notice)
{
    unsigned limit = dir->calls ? DMR_LOG_COUNT : DMR_CONTACT_COUNT;
    lcd_text(2, 0, notice ? notice : dir->calls ? LABEL("通话记录", "Call history") :
                                                 LABEL("联系人", "Contacts"));
    if (!dir->count) {
        lcd_text(2, 16, dir->scanned < limit ? LABEL("读取中", "Reading") : LABEL("没有记录", "No records"));
        return;
    }
    unsigned start = dir->cursor / LIST_ROWS * LIST_ROWS;
    for (unsigned i = 0; i < LIST_ROWS && start + i < dir->count; ++i) {
        unsigned index = directory_row_index(dir, start + i);
        unsigned y = 16u * (i + 1u);
        char id[DMR_ID_TEXT_SIZE];
        if (dir->calls) {
            DmrLogPeer peer;
            if (dmr_read_log_peer(read_stock, index, &peer)) {
                lcd_text(4, y, peer.incoming ? LABEL("来话", "In") : LABEL("呼出", "Out"));
                dmr_id_text(id, peer.id);
                lcd_text(38, y, id);
            }
        } else {
            DmrContact contact;
            if (dmr_read_contact(read_stock, index, &contact)) {
                dmr_id_text(id, contact.id);
                lcd_text(4, y, *contact.name ? contact.name : id);
            }
        }
        if (i + start == dir->cursor) {
            lcd_highlight(y);
        }
    }
}

bool select_directory_target(const DmrDirectory *dir, RadioView *view)
{
    unsigned index = directory_row_index(dir, dir->cursor);
    if (dir->calls) {
        DmrLogPeer peer;
        if (!dmr_read_log_peer(read_stock, index, &peer)) {
            return false;
        }
        view->memory_dmr.contact_id = peer.id;
        view->memory_dmr.contact_type = peer.type;
    } else {
        DmrContact contact;
        if (!dmr_read_contact(read_stock, index, &contact)) {
            return false;
        }
        view->memory_dmr.contact_id = contact.id;
        view->memory_dmr.contact_type = contact.type;
    }
    request_dmr_profile(&view->memory_dmr);
    return true;
}

void draw_dmr_options(const RadioView *view, const DmrEditor *editor)
{
    Line line = {0};
    const DmrProfile *profile = &view->memory_dmr;
    char target[DMR_ID_TEXT_SIZE];
    dmr_id_text(target, profile->contact_id);
    if (editor->editing) {
        if (editor->cursor == DMR_EDIT_TARGET) {
            lcd_text(2, 0, LABEL("设定呼叫目标", "Temporary target"));
            lcd_frequency(4, 14, editor->count ? editor->entry : target);
            lcd_text(2, 34, editor->value ? LABEL("组呼 上下切换", "Group, use arrows") :
                                          LABEL("单呼 上下切换", "Private, arrows"));
        } else if (editor->cursor == DMR_EDIT_POWER) {
            draw_memory_power(editor, true);
            return;
        } else {
            lcd_text(2, 0, editor->cursor == DMR_EDIT_SLOT ? LABEL("时隙", "Time slot") :
                                                           LABEL("色码", "Color code"));
            line_number(&line, editor->value);
            draw_line(16, &line);
        }
        lcd_text(2, 49, editor->error ? editor->error : LABEL("确认保存 返回取消", "OK save BACK undo"));
        return;
    }
    lcd_text(2, 0, LABEL("数字设置", "DMR settings"));
    unsigned start = editor->cursor / LIST_ROWS * LIST_ROWS;
    for (unsigned i = 0; i < LIST_ROWS && start + i < DMR_EDIT_COUNT; ++i) {
        unsigned field = start + i;
        unsigned y = 16u * (i + 1u);
        switch (field) {
        case DMR_EDIT_TARGET:
            line_text(&line, LABEL("目标 ", "Target "));
            line_text(&line, target);
            break;
        case DMR_EDIT_SLOT:
            line_text(&line, LABEL("时隙 ", "Time slot "));
            line_number(&line, profile->channel.time_slot);
            break;
        case DMR_EDIT_COLOR:
            line_text(&line, LABEL("色码 ", "Color code "));
            line_number(&line, profile->channel.color_code);
            break;
        case DMR_EDIT_CONTACTS:
            line_text(&line, LABEL("联系人", "Contacts"));
            break;
        case DMR_EDIT_CALLS:
            line_text(&line, LABEL("通话记录", "Call history"));
            break;
        case DMR_EDIT_PRESET:
            line_text(&line, LABEL("重读码表信道", "Reload channel"));
            break;
        case DMR_EDIT_POWER:
            if (follows_user(view)) line_text(&line, LABEL("全局", "Global "));
            line_text(&line, fm_power_label(dmr_power(view)));
            break;
        }
        draw_line(y, &line);
        if (field == editor->cursor) {
            lcd_highlight(y);
        }
    }
}

bool handle_dmr_editor(DmrEditor *editor, RadioView *view, uint32_t pressed)
{
    DmrProfile *profile = &view->memory_dmr;
    bool move = (pressed & (KEY_UP | KEY_DOWN)) != 0;
    if (pressed & KEY_BACK) {
        if (!editor->editing) {
            return false;
        }
        editor->editing = false;
        return true;
    }
    if (!editor->editing) {
        if (move) {
            editor->cursor = move_selection(editor->cursor, DMR_EDIT_COUNT, pressed);
        } else if ((pressed & KEY_MENU) && editor->cursor == DMR_EDIT_PRESET) {
            if (select_channel(view, view->slot, false) == CHANNEL_READY) {
                return false;
            }
        } else if (pressed & KEY_MENU) {
            editor->editing = true;
            editor->follow = follows_user(view);
            editor->value = editor->cursor == DMR_EDIT_SLOT ? profile->channel.time_slot :
                            editor->cursor == DMR_EDIT_COLOR ? profile->channel.color_code :
                            editor->cursor == DMR_EDIT_POWER ? dmr_power(view) :
                                                               profile->contact_type != 1u;
            editor->entry[0] = '\0';
            editor->count = 0;
            editor->error = NULL;
        }
        return true;
    }
    if (editor->cursor == DMR_EDIT_POWER) {
        memory_power_key(editor, view, pressed);
        return true;
    }
    int digit = key_digit(pressed);
    if (editor->cursor == DMR_EDIT_TARGET) {
        if (move) {
            editor->value ^= 1u;
        } else if (digit >= 0) {
            if (editor->count == 8) {
                editor->count = 0;
            }
            enter_digit(editor->entry, &editor->count, (unsigned)digit, false);
            editor->error = NULL;
        } else if (pressed & KEY_HASH) {
            editor->count = 0;
            editor->entry[0] = '\0';
            editor->error = NULL;
        }
    } else if (move) {
        if (editor->cursor == DMR_EDIT_SLOT) {
            editor->value = editor->value == 1 ? 2u : 1u;
        } else {
            editor->value = move_selection(editor->value, 16, pressed & KEY_UP ? KEY_DOWN : KEY_UP);
        }
    }
    if (pressed & KEY_MENU) {
        switch (editor->cursor) {
        case DMR_EDIT_TARGET:
            if (!editor->count) {
                editor->editing = false;
                return true;
            }
            if (!dmr_set_target(profile, parse_entry(editor->entry, 10), editor->value != 0)) {
                editor->error = LABEL("目标ID超出范围", "Invalid target ID");
                return true;
            }
            break;
        case DMR_EDIT_SLOT: profile->channel.time_slot = (uint8_t)editor->value; break;
        case DMR_EDIT_COLOR: profile->channel.color_code = (uint8_t)editor->value; break;
        }
        view->channel.stock = profile->channel;
        request_dmr_profile(profile);
        editor->editing = false;
    }
    return true;
}

bool confirm_entry(RadioView *view, const char *entry, unsigned count, const char **notice)
{
    uint32_t number = parse_entry(entry, 10);
    if (view->mode == RADIO_VFO) {
        if (count < 6u) {
            *notice = LABEL("频率至少六位", "Enter 6-8 digits");
            return false;
        }
        for (; count < 8u; ++count) {
            number *= 10u;
        }
        FmBand band;
        if (!fm_band(number, &band)) {
            *notice = LABEL("频率超出范围", "Outside VHF/UHF");
            return false;
        }
        view->vfo.frequency_10hz = number;
        view->vfo.tx_10hz = 0;
        return true;
    }
    if (!number || number > STOCK_CHANNEL_COUNT) {
        *notice = LABEL("信道号 1-1024", "Channel range 1-1024");
        return false;
    }
    unsigned slot = number - 1u;
    ChannelResult result = select_channel(view, slot, false);
    if (result != CHANNEL_READY) {
        *notice = channel_error(result);
        return false;
    }
    if (view->zone_active && channel_index(channel_list(view), slot) == view->zone.count) {
        view->zone_active = false;
        *notice = LABEL("已切到全信道", "All channels mode");
    }
    view->memory_scan = false;
    return true;
}

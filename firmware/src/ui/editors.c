#include "ui.h"

#include <string.h>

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

static void delete_digit(FmEditor *editor, bool frequency)
{
    unsigned n = --editor->count;
    editor->entry[n + (frequency && n > 3u)] = 0;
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
    case CHANNEL_EMPTY: return TR(STR_EMPTY_CHANNEL);
    case CHANNEL_UNSUPPORTED: return TR(STR_UNSUPPORTED_CHANNEL);
    case CHANNEL_UNSUPPORTED_AM: return TR(STR_AM_UNSUPPORTED);
    case CHANNEL_UNSUPPORTED_SSB: return TR(STR_SSB_UNSUPPORTED);
    case CHANNEL_READ_ERROR: return TR(STR_CHANNEL_READ_FAILED);
    case CHANNEL_READY: return NULL;
    }
    return NULL;
}

static const char *fm_field_label(unsigned field)
{
    const char *const names[] = {
        TR(STR_STEP), TR(STR_SQUELCH), TR(STR_BANDWIDTH),
        TR(STR_TX_FREQ), TR(STR_RX_TONE), TR(STR_TX_TONE),
        TR(STR_POWER), TR(STR_TX_LIMIT), TR(STR_BUSY_LOCK),
        TR(STR_RX_ONLY)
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
    case FM_POWER_HIGH: return TR(STR_HIGH_POWER);
    case FM_POWER_ULTRA_LOW: return TR(STR_ULTRA_LOW);
    default: return TR(STR_LOW_POWER);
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
    case FM_EDIT_BW: line_text(line, value ? TR(STR_NARROW) : TR(STR_WIDE)); break;
    case FM_EDIT_TX_FREQ:
        if (editor->editing && editor->count) {
            line_text(line, editor->entry);
        } else if (settings->tx_10hz && settings->tx_10hz != settings->frequency_10hz) {
            line_frequency(line, settings->tx_10hz);
        } else {
            line_text(line, TR(STR_SIMPLEX));
        }
        break;
    case FM_EDIT_RX_TONE:
    case FM_EDIT_TX_TONE:
        if (editor->editing) {
            const char *const types[] = {TR(STR_NONE), "CTCSS", "DCS-N", "DCS-R"};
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
            line_text(line, TR(STR_OFF));
        }
        break;
    case FM_EDIT_ADMIT:
        line_text(line, value == 1 ? TR(STR_CARRIER) : value == 2 ?
                        TR(STR_MATCHED_TONE) : TR(STR_OFF));
        break;
    case FM_EDIT_RX_ONLY: line_text(line, value ? TR(STR_ON) : TR(STR_OFF)); break;
    }
}

void draw_power_options(const char *title, unsigned current, unsigned focus, const char *error)
{
    draw_header_bar(error ? error : title, 1, 1);
    for (unsigned i = 0; i < FM_POWER_COUNT; ++i)
        choice_row(i, i == FM_POWER_ULTRA_LOW ? TR(STR_ULOW_TEST) : fm_power_label((FmPower)i),
                   i == current, i == focus);
}

static void draw_memory_power(const RadioView *view, const FmEditor *editor, bool digital)
{
    const char *title = editor->follow ? TR(STR_GLOBAL_POWER) :
                        digital ? TR(STR_DMR_POWER) : TR(STR_CHANNEL_POWER);
    unsigned current = editor->follow ? user_power() :
                       digital ? dmr_power(view) : view->memory_fm.power;
    draw_power_options(title, current, editor->value, editor->error);
    if (!editor->error) lcd_right_text(126, 0, editor->follow ? TR(STR_HASH_USE_FIXED) : TR(STR_HASH_USE_GLOBAL));
}

static const unsigned fm_choices[FM_EDIT_COUNT] = {
    FM_STEP_COUNT, FM_SQL_MAX + 1u, 2, 0, 4, 4, FM_POWER_COUNT, 64, 3, 2
};

static void memory_power_key(FmEditor *editor, RadioView *view, uint32_t pressed)
{
    editor->error = NULL;
    if (pressed & KEY_HASH) {
        editor->follow = !editor->follow;
        if (editor->follow) editor->value = user_power();
    } else if (pressed & (KEY_UP | KEY_DOWN)) {
        editor->value = move_selection(editor->value, FM_POWER_COUNT, pressed);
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
        draw_memory_power(view, editor, false);
        return;
    }
    Line line = {0};
    unsigned selected = editor->cursor;
    if (editor->editing) {
        const char *title = fm_field_label(selected);
        unsigned saved = fm_edit_value(settings, selected);
        if (selected == FM_EDIT_POWER) {
            draw_power_options(title, saved, editor->value, editor->error);
        } else if (selected == FM_EDIT_TX_FREQ || ((selected == FM_EDIT_RX_TONE ||
                   selected == FM_EDIT_TX_TONE) && editor->tone_entry)) {
            draw_header_bar(editor->error ? editor->error : title, 1, 1);
            if (!editor->count) {
                if (selected == FM_EDIT_TX_FREQ) {
                    if (settings->tx_10hz) line_frequency(&line, settings->tx_10hz);
                } else if (saved == editor->value) line_tone(&line, fm_edit_tone(settings, selected));
            }
            input_box(editor->count ? editor->entry : line.text);
            lcd_text(2, 48, selected == FM_EDIT_TX_FREQ ? TR(STR_DIGITS_0_SIMPLEX) :
                        editor->value == TONE_CTCSS ? TR(STR_CTCSS_HINT) : TR(STR_DCS_HINT));
        } else {
            unsigned count = fm_choices[selected];
            unsigned first = choice_start(editor->value, count);
            draw_header_bar(editor->error ? editor->error : title, editor->value + 1, count);
            for (unsigned i = first; i < count && i < first + LIST_ROWS; ++i) {
                FmEditor candidate = {.editing = true, .value = i};
                line = (Line){0};
                draw_fm_value(&line, settings, selected, &candidate);
                choice_row(i - first, line.text, saved == i, editor->value == i);
            }
        }
        return;
    }
    unsigned first = vfo ? 0u : packet_active_mode()>=APRS_POSITION ? FM_EDIT_POWER : 1u;
    unsigned count = FM_EDIT_COUNT - first;
    unsigned pages = (count + LIST_ROWS - 1u) / LIST_ROWS;
    draw_header_bar(first==FM_EDIT_POWER ? "APRS" : TR(STR_FM_SETTINGS), (selected - first) / LIST_ROWS + 1u, pages);
    unsigned start = first + ((selected - first) / LIST_ROWS) * LIST_ROWS;
    for (unsigned i = 0; i < LIST_ROWS && start + i < FM_EDIT_COUNT; ++i) {
        unsigned field = start + i;
        unsigned y = 16u * (i + 1u);
        const char *label = field == FM_EDIT_POWER && follows_user(view) ?
                            TR(STR_GLOBAL_PREFIX) : fm_field_label(field);
        lcd_text(2, y, label);
        draw_fm_value(&line, settings, field, editor);
        lcd_right_text(126, y, line.text);
        line.length = 0;
        line.text[0] = '\0';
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
            editor->error = TR(STR_USE_6_8_DIGITS);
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
                        editor->error = TR(STR_DCS_DIGITS_0_7);
                        return false;
                    }
                }
            }
            RadioTone candidate = {.kind = (ToneKind)value,
                                   .value = (uint16_t)parse_entry(editor->entry, dcs ? 8 : 10),
                                   .alternate_word = tone->alternate_word};
            if (editor->count < 3 || (dcs && editor->count != 3) || !radio_tone_valid(candidate)) {
                editor->error = TR(STR_INVALID_TONE);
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
        if (editor->tone_entry) {
            editor->tone_entry = false;
            editor->count = 0;
            editor->entry[0] = 0;
            editor->error = NULL;
            return true;
        }
        editor->editing = false;
        return true;
    }
    if (!editor->editing) {
        unsigned first = vfo ? 0u : packet_active_mode()>=APRS_POSITION ? FM_EDIT_POWER : 1u;
        if (move) {
            editor->cursor = first + move_selection(field - first, FM_EDIT_COUNT - first, pressed);
        } else if (pressed & KEY_MENU) {
            editor->editing = true;
            editor->tone_entry = false;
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
        if (tone && editor->value && !editor->tone_entry) editor->tone_entry = true;
        else {
            editor->editing = !fm_apply_edit(settings, editor);
            if (!editor->editing) editor->tone_entry = false;
        }
    } else if (digit >= 0 && (field == FM_EDIT_TX_FREQ || (tone && editor->value))) {
        editor->tone_entry = tone;
        unsigned limit = field == FM_EDIT_TX_FREQ ? 8u : editor->value == TONE_CTCSS ? 4u : 3u;
        if (editor->count == limit) {
            editor->count = 0;
        }
        enter_digit(editor->entry, &editor->count, (unsigned)digit, field == FM_EDIT_TX_FREQ);
        editor->error = NULL;
    } else if ((pressed & KEY_STAR) && editor->count) {
        delete_digit(editor, field == FM_EDIT_TX_FREQ);
        editor->error = NULL;
    } else if (pressed & KEY_HASH) {
        editor->entry[0] = '\0';
        editor->count = 0;
        editor->error = NULL;
    } else if (move && !editor->tone_entry && field != FM_EDIT_TX_FREQ) {
        editor->value = move_selection(editor->value, fm_choices[field], pressed);
        editor->entry[0] = '\0';
        editor->count = 0;
        editor->error = NULL;
    }
    return true;
}

static void format_display_value(Line *line, unsigned field, unsigned value)
{
    if (field == DISPLAY_LIGHT_TIME || field == DISPLAY_AUTOLOCK) {
        if (value) {
            line_number(line, stock_timeout_ms((uint8_t)value) / 1000u);
            line_char(line, 's');
        } else if (field == DISPLAY_LIGHT_TIME) {
            line_text(line, TR(STR_ALWAYS_ON));
        } else {
            line_text(line, TR(STR_OFF));
        }
    } else if (field == DISPLAY_LANGUAGE) {
        static const UiStr lang_names[UI_LANG_PREF_COUNT] = {
            STR_LANG_AUTO, STR_LANG_ZH, STR_LANG_EN
        };
        line_text(line, TR(lang_names[value < UI_LANG_PREF_COUNT ? value : 0u]));
    } else {
        line_number(line, value);
    }
}

static const unsigned display_choices[DISPLAY_COUNT] = {UI_LANG_PREF_COUNT, 5, 64, 51, 64};

void draw_display_options(const DisplaySettings *display, const char *notice)
{
    const char *const labels[] = {
        TR(STR_LANGUAGE), TR(STR_BRIGHTNESS), TR(STR_LIGHT_TIME),
        TR(STR_CONTRAST), TR(STR_AUTO_LOCK)
    };
    Line line = {0};
    if (display->editing) {
        unsigned field = display->cursor, count = display_choices[field];
        unsigned first = choice_start(display->value, count);
        draw_header_bar(labels[field], display->value + 1u, count);
        for (unsigned i = first; i < count && i < first + LIST_ROWS; ++i) {
            line = (Line){0};
            format_display_value(&line, field, i);
            choice_row(i - first, line.text, display->values[field] == i, display->value == i);
        }
        return;
    }
    unsigned pages = (DISPLAY_COUNT + LIST_ROWS - 1u) / LIST_ROWS;
    draw_header_bar(notice ? notice : TR(STR_DISPLAY_AND_KEYS), display->cursor / LIST_ROWS + 1u, pages);
    unsigned start = display->cursor / LIST_ROWS * LIST_ROWS;
    for (unsigned i = 0; i < LIST_ROWS && start + i < DISPLAY_COUNT; ++i) {
        unsigned field = start + i;
        unsigned y = 16u * (i + 1u);
        lcd_text(2, y, labels[field]);
        format_display_value(&line, field, display->values[field]);
        lcd_right_text(126, y, line.text);
        line.length = 0;
        line.text[0] = '\0';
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
        } else if (field == DISPLAY_LANGUAGE) {
            ui_i18n_set_pref((UiLangPref)display->values[field]);
        }
    } else if (pressed & KEY_MENU) {
        display->values[field] = display->value;
        if (field == DISPLAY_LANGUAGE) {
            ui_i18n_set_pref((UiLangPref)display->value);
        }
        display->editing = false;
    } else if (move) {
        display->value = move_selection(display->value, display_choices[field], pressed);
        if (field == DISPLAY_LANGUAGE) ui_i18n_set_pref((UiLangPref)display->value);
        if (field == DISPLAY_CONTRAST) lcd_set_contrast((uint8_t)display->value);
    }
    return true;
}

static unsigned directory_storage_index(const DmrDirectory *dir, unsigned offset)
{
    return dir->calls ? (dir->log_head + DMR_LOG_COUNT - 1u - offset) % DMR_LOG_COUNT : offset;
}

bool directory_scan(DmrDirectory *dir)
{
    enum { DMR_LOG_DISPLAY_MAX = 30 };
    unsigned limit = dir->calls ? DMR_LOG_COUNT : DMR_CONTACT_COUNT;
    if (dir->scanned >= limit) {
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
            dir->empty_run = 0;
            if (dir->calls) {
                /* Collapse consecutive duplicate call log peers (e.g. repeated
                 * stock talkgroup entries) and cap display to the newest 30. */
                if (dir->count > 0 && peer.incoming == dir->last_peer.incoming &&
                    peer.type == dir->last_peer.type && peer.id == dir->last_peer.id) {
                    continue;
                }
                dir->last_peer = peer;
            }
            dir->usable[offset / 8u] |= (uint8_t)(1u << (offset % 8u));
            ++dir->count;
            dir->cache_valid = false;
            changed = true;
            if (dir->calls && dir->count >= DMR_LOG_DISPLAY_MAX) {
                dir->scanned = limit;
                break;
            }
        } else if (dir->calls && dir->count > 0) {
            if (++dir->empty_run >= 4u) {
                /* Call log entries are written contiguously before log_head;
                 * once a contiguous block ends, stop scanning trailing empty slots. */
                dir->scanned = limit;
                break;
            }
        }
    }
    return changed || (dir->scanned >= limit && dir->count == 0);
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

void draw_dmr_directory(DmrDirectory *dir, const char *notice)
{
    unsigned limit = dir->calls ? DMR_LOG_COUNT : DMR_CONTACT_COUNT;
    unsigned pages = dir->count ? (dir->count + LIST_ROWS - 1u) / LIST_ROWS : 1u;
    draw_header_bar(notice ? notice : dir->calls ? TR(STR_CALL_HISTORY) : TR(STR_CONTACTS),
                    dir->cursor / LIST_ROWS + 1u, pages);
    if (!dir->count) {
        lcd_text(2, 16, dir->scanned < limit ? TR(STR_READING) : TR(STR_NO_RECORDS));
        return;
    }
    unsigned start = dir->cursor / LIST_ROWS * LIST_ROWS;
    if (!dir->cache_valid || dir->cache_start != start) {
        memset(&dir->page, 0, sizeof dir->page);
        for (unsigned i = 0; i < LIST_ROWS && start + i < dir->count; ++i) {
            unsigned index = directory_row_index(dir, start + i);
            if (dir->calls) {
                dmr_read_log_peer(read_stock, index, &dir->page.logs[i]);
            } else {
                dmr_read_contact(read_stock, index, &dir->page.contacts[i]);
            }
        }
        dir->cache_start = start;
        dir->cache_valid = true;
    }
    for (unsigned i = 0; i < LIST_ROWS && start + i < dir->count; ++i) {
        unsigned y = 16u * (i + 1u);
        char id[DMR_ID_TEXT_SIZE];
        if (dir->calls) {
            const DmrLogPeer *peer = &dir->page.logs[i];
            if (peer->type) {
                lcd_text(4, y, peer->incoming ? TR(STR_CALL_IN) : TR(STR_CALL_OUT));
                dmr_id_text(id, peer->id);
                lcd_text(38, y, id);
            }
        } else {
            const DmrContact *contact = &dir->page.contacts[i];
            if (contact->type) {
                dmr_id_text(id, contact->id);
                lcd_text(4, y, *contact->name ? contact->name : id);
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
    uint32_t id;
    uint8_t type;
    if (dir->calls) {
        DmrLogPeer peer;
        if (!dmr_read_log_peer(read_stock, index, &peer)) {
            return false;
        }
        id = peer.id;
        type = peer.type;
    } else {
        DmrContact contact;
        if (!dmr_read_contact(read_stock, index, &contact)) {
            return false;
        }
        id = contact.id;
        type = contact.type;
    }
    if (view->mode == RADIO_VFO_DMR) {
        view->vfo_dmr.contact_id = id;
        view->vfo_dmr.contact_type = type;
        sync_vfo_dmr(view);
    } else {
        view->memory_dmr.contact_id = id;
        view->memory_dmr.contact_type = type;
        request_dmr_profile(&view->memory_dmr);
    }
    return true;
}

void draw_dmr_options(const RadioView *view, const DmrEditor *editor)
{
    Line line = {0};
    bool vfo = view->mode == RADIO_VFO_DMR;
    const DmrProfile *profile = active_dmr_profile(view);
    char target[DMR_ID_TEXT_SIZE];
    dmr_id_text(target, profile->contact_id);
    if (editor->editing) {
        if (editor->cursor == DMR_EDIT_TARGET) {
            const char *badge = editor->value ? TR(STR_CALL_GROUP) : TR(STR_CALL_PRIVATE);
            unsigned bw = lcd_text_width(badge);
            lcd_text(2, 0, badge);
            lcd_invert_rect(1, 0, bw + 2u, 15);
            lcd_text(bw + 6u, 0, TR(STR_TEMPORARY_TARGET));
            if (editor->count) {
                lcd_right_text(126, 0, TR(STR_CLEAR_INPUT));
            }
            lcd_rect(0, 15, 128, 1);
            input_box(editor->count ? editor->entry : target);
            lcd_text(2, 48, editor->error ? editor->error : TR(STR_CALL_TOGGLE_HINT));
        } else if (editor->cursor == DMR_EDIT_POWER) {
            if (vfo) draw_power_options(TR(STR_DMR_POWER), dmr_power(view), editor->value, editor->error);
            else draw_memory_power(view, editor, true);
        } else if (vfo && editor->cursor == DMR_EDIT_PRESET) {
            draw_header_bar(editor->error ? editor->error : TR(STR_TX_FREQ), 1, 1);
            if (view->vfo.tx_10hz) line_frequency(&line, view->vfo.tx_10hz);
            input_box(editor->count ? editor->entry : line.text);
            lcd_text(2, 48, TR(STR_DIGITS_0_SIMPLEX));
        } else {
            bool slot = editor->cursor == DMR_EDIT_SLOT;
            unsigned count = slot ? 2 : 16;
            unsigned start = choice_start(editor->value - slot, count);
            unsigned saved = slot ? profile->channel.time_slot : profile->channel.color_code;
            draw_header_bar(slot ? TR(STR_TIME_SLOT) : TR(STR_COLOR_CODE), editor->value + !slot, count);
            for (unsigned i = start; i < count && i < start + LIST_ROWS; ++i) {
                line = (Line){0};
                if (slot) line_text(&line, "TS ");
                line_number(&line, i + slot);
                choice_row(i - start, line.text, saved == i + slot, editor->value == i + slot);
            }
        }
        return;
    }
    unsigned pages = (DMR_EDIT_COUNT + LIST_ROWS - 1u) / LIST_ROWS;
    draw_header_bar(TR(STR_DMR_SETTINGS), editor->cursor / LIST_ROWS + 1u, pages);
    unsigned start = editor->cursor / LIST_ROWS * LIST_ROWS;
    for (unsigned i = 0; i < LIST_ROWS && start + i < DMR_EDIT_COUNT; ++i) {
        unsigned field = start + i;
        unsigned y = 16u * (i + 1u);
        switch (field) {
        case DMR_EDIT_TARGET:
            lcd_text(2, y, TR(STR_TARGET_PREFIX));
            lcd_right_text(126, y, target);
            break;
        case DMR_EDIT_SLOT:
            lcd_text(2, y, TR(STR_TIME_SLOT));
            line_number(&line, profile->channel.time_slot);
            lcd_right_text(126, y, line.text);
            break;
        case DMR_EDIT_COLOR:
            lcd_text(2, y, TR(STR_COLOR_CODE));
            line_number(&line, profile->channel.color_code);
            lcd_right_text(126, y, line.text);
            break;
        case DMR_EDIT_PRESET:
            if (vfo) {
                lcd_text(2, y, TR(STR_TX_FREQ));
                if (view->vfo.tx_10hz) {
                    line_frequency(&line, view->vfo.tx_10hz);
                    lcd_right_text(126, y, line.text);
                } else {
                    lcd_right_text(126, y, TR(STR_SIMPLEX));
                }
            } else {
                lcd_text(2, y, TR(STR_RELOAD_CHANNEL));
            }
            break;
        case DMR_EDIT_POWER:
            lcd_text(2, y, follows_user(view) ? TR(STR_GLOBAL_PREFIX) : TR(STR_POWER));
            lcd_right_text(126, y, fm_power_label(dmr_power(view)));
            break;
        }
        line.length = 0;
        line.text[0] = '\0';
        if (field == editor->cursor) {
            lcd_highlight(y);
        }
    }
}

bool handle_dmr_editor(DmrEditor *editor, RadioView *view, uint32_t pressed)
{
    bool vfo = view->mode == RADIO_VFO_DMR;
    const DmrProfile *active = active_dmr_profile(view);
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
        } else if ((pressed & KEY_MENU) && !vfo && editor->cursor == DMR_EDIT_PRESET) {
            if (select_channel(view, view->slot, false) == CHANNEL_READY) {
                return false;
            }
        } else if (pressed & KEY_MENU) {
            editor->editing = true;
            editor->follow = follows_user(view);
            editor->value = editor->cursor == DMR_EDIT_SLOT ? active->channel.time_slot :
                            editor->cursor == DMR_EDIT_COLOR ? active->channel.color_code :
                            editor->cursor == DMR_EDIT_POWER ? dmr_power(view) :
                                                               active->contact_type != 1u;
            editor->entry[0] = '\0';
            editor->count = 0;
            editor->error = NULL;
        }
        return true;
    }
    if (editor->cursor == DMR_EDIT_POWER) {
        if (vfo) {
            if (move) {
                editor->value = move_selection(editor->value, FM_POWER_COUNT,
                                               pressed);
            } else if (pressed & KEY_MENU) {
                view->vfo.power = (FmPower)editor->value;
                sync_vfo_dmr(view);
                editor->editing = false;
            }
        } else {
            memory_power_key(editor, view, pressed);
        }
        return true;
    }
    int digit = key_digit(pressed);
    if (vfo && editor->cursor == DMR_EDIT_PRESET) {
        if (digit >= 0) {
            if (editor->count == 8u) {
                editor->count = 0;
            }
            enter_digit(editor->entry, &editor->count, (unsigned)digit, true);
            editor->error = NULL;
        } else if ((pressed & KEY_STAR) && editor->count) {
            delete_digit(editor, true);
            editor->error = NULL;
        } else if (pressed & KEY_HASH) {
            editor->count = 0;
            editor->entry[0] = '\0';
            editor->error = NULL;
        } else if (pressed & KEY_MENU) {
            if (!editor->count) {
                editor->editing = false;
                return true;
            }
            if (editor->count == 1u && editor->entry[0] == '0') {
                view->vfo.tx_10hz = 0;
            } else if (editor->count < 6u) {
                editor->error = TR(STR_USE_6_8_DIGITS);
                return true;
            } else {
                uint32_t tx = parse_entry(editor->entry, 10);
                for (unsigned n = editor->count; n < 8u; ++n) {
                    tx *= 10u;
                }
                FmBand band;
                if (!fm_band(tx, &band)) {
                    editor->error = TR(STR_OUTSIDE_VHF_UHF);
                    return true;
                }
                view->vfo.tx_10hz = tx == view->vfo.frequency_10hz ? 0u : tx;
            }
            sync_vfo_dmr(view);
            editor->editing = false;
        }
        return true;
    }
    if (editor->cursor == DMR_EDIT_TARGET) {
        if (move) {
            editor->value ^= 1u;
        } else if (digit >= 0) {
            if (editor->count == 8) {
                editor->count = 0;
            }
            enter_digit(editor->entry, &editor->count, (unsigned)digit, false);
            editor->error = NULL;
        } else if ((pressed & KEY_STAR) && editor->count) {
            delete_digit(editor, false);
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
            editor->value = move_selection(editor->value, 16, pressed);
        }
    }
    if (pressed & KEY_MENU) {
        if (vfo) {
            switch (editor->cursor) {
            case DMR_EDIT_TARGET:
                if (!editor->count) {
                    editor->editing = false;
                    return true;
                }
                {
                    DmrProfile temp = *active;
                    if (!dmr_set_target(&temp, parse_entry(editor->entry, 10), editor->value != 0)) {
                        editor->error = TR(STR_INVALID_TARGET_ID);
                        return true;
                    }
                    view->vfo_dmr.contact_id = temp.contact_id;
                    view->vfo_dmr.contact_type = temp.contact_type;
                }
                break;
            case DMR_EDIT_SLOT: view->vfo_dmr.time_slot = (uint8_t)editor->value; break;
            case DMR_EDIT_COLOR: view->vfo_dmr.color_code = (uint8_t)editor->value; break;
            }
            sync_vfo_dmr(view);
            editor->editing = false;
            return true;
        }
        DmrProfile *profile = &view->memory_dmr;
        switch (editor->cursor) {
        case DMR_EDIT_TARGET:
            if (!editor->count) {
                editor->editing = false;
                return true;
            }
            if (!dmr_set_target(profile, parse_entry(editor->entry, 10), editor->value != 0)) {
                editor->error = TR(STR_INVALID_TARGET_ID);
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
    if (radio_is_vfo(view->mode)) {
        if (count < 6u) {
            *notice = TR(STR_ENTER_6_8_DIGITS);
            return false;
        }
        for (; count < 8u; ++count) {
            number *= 10u;
        }
        FmBand band;
        if (!fm_band(number, &band)) {
            *notice = TR(STR_OUTSIDE_VHF_UHF);
            return false;
        }
        view->vfo.frequency_10hz = number;
        view->vfo.tx_10hz = 0;
        if (view->mode == RADIO_VFO_DMR) {
            sync_vfo_dmr(view);
        }
        return true;
    }
    if (!number || number > STOCK_CHANNEL_COUNT) {
        *notice = TR(STR_CHANNEL_RANGE_1_1024);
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
        *notice = TR(STR_ALL_CHANNELS_MODE);
    }
    view->memory_scan = false;
    return true;
}

/* The stored identity and TX permission are immutable here. A call destination
 * can switch between the programmed value and the protocol's general call. */
static const char *general_call(RadioMode mode)
{
    return mode == RADIO_MEMORY_M17 ? "@ALL" : "CQCQCQ";
}

static unsigned dv_max(RadioMode mode, unsigned cursor)
{
    if (mode == RADIO_MEMORY_DSTAR) return 1;
    if (mode == RADIO_MEMORY_M17) return cursor ? 1 : 15;
    return cursor ? 65535 : mode == RADIO_MEMORY_P25 ? 4095 : 63;
}

static bool edit_dv(RadioView *view, StreamEditor *e, uint32_t keys)
{
    RadioMode mode = view->mode;
    DvSettings *dv = &view->memory_dmr.channel.dv;
    const char *stored = view->channel.stock.dv.ur;
    bool calls = mode == RADIO_MEMORY_M17 || mode == RADIO_MEMORY_DSTAR;
    bool ur = calls && (e->cursor || mode == RADIO_MEMORY_DSTAR);
    unsigned max = dv_max(mode, e->cursor);
    int digit = key_digit(keys);
    if (!e->editing) {
        if (keys & KEY_BACK) return false;
        if ((keys & (KEY_UP | KEY_DOWN)) && mode != RADIO_MEMORY_DSTAR) e->cursor ^= 1;
        if (!(keys & KEY_MENU) && (digit < 0 || ur)) return true;
        e->editing = true;
        e->digits = 0;
        e->value = ur ? (unsigned)(strcmp(stored, dv->ur) != 0) : e->cursor ? dv->target : dv->access;
    } else if (keys & KEY_BACK) {
        e->editing = false;
    } else if (keys & KEY_MENU) {
        if (!ur && (e->value > max || (e->cursor && !e->value))) return true;
        if (ur) {
            const char *target = e->value ? general_call(mode) : stored;
            memset(dv->ur, 0, sizeof dv->ur);
            memcpy(dv->ur, target, strlen(target));
        } else if (e->cursor)
            dv->target = (uint16_t)e->value;
        else
            dv->access = (uint16_t)e->value;
        request_dmr_profile(&view->memory_dmr);
        e->editing = false;
    } else if (keys & (KEY_UP | KEY_DOWN)) {
        e->value = (e->value + ((keys & KEY_UP) ? 1u : max)) % (max + 1u);
        e->digits = 0;
    } else if ((keys & KEY_STAR) && e->digits) {
        e->value /= 10;
        --e->digits;
    }
    if (!ur && digit >= 0 && e->editing) {
        unsigned value = e->digits ? e->value * 10u + (unsigned)digit : (unsigned)digit;
        if (e->digits < 6) {
            e->value = value;
            ++e->digits;
        }
    }
    return true;
}

static void draw_dv(const RadioView *view, const StreamEditor *e)
{
    const DvSettings *dv = &view->memory_dmr.channel.dv;
    bool calls = view->mode == RADIO_MEMORY_DSTAR || view->mode == RADIO_MEMORY_M17;
    draw_header_bar(TR(STR_DV_TEMP), 1, 1);
    for (unsigned i = 0; i < (view->mode == RADIO_MEMORY_DSTAR ? 1u : 2u); i++) {
        Line line = {0};
        bool edit = e->editing && e->cursor == i;
        bool ur = calls && (i || view->mode == RADIO_MEMORY_DSTAR);
        line_text(&line, ur ? "UR" : i ? (dv->individual ? "ID" : "TG") : access_name(view->mode));
        line_char(&line, edit ? '<' : ' ');
        if (ur)
            line_text(&line, !edit      ? dv->ur
                             : e->value ? general_call(view->mode)
                                        : view->channel.stock.dv.ur);
        else
            line_number(&line, edit ? e->value : i ? dv->target : dv->access);
        if (edit) line_char(&line, '>');
        if (!ur) {
            unsigned value = edit ? e->value : i ? dv->target : dv->access;
            if ((i && !value) || value > dv_max(view->mode, i))
                line_text(&line, " !");
            else if (!i && view->mode == RADIO_MEMORY_P25) {
                line_text(&line, " 0x");
                line_nac(&line, value);
            }
        }
        draw_line(16 + i * 16, &line);
        if (e->cursor == i) lcd_highlight(16 + i * 16);
    }
    Line identity = {0};
    line_text(&identity, "MY ");
    if (calls)
        line_text(&identity, dv->my);
    else
        line_number(&identity, dv->source);
    draw_line(48, &identity);
}

/* Per-side overrides last until reloading the channel. CPS owns the callsign
 * and RX-only policy. A menu change must never enable TX. */
bool handle_stream_editor(RadioView *view, StreamEditor *editor, uint32_t pressed)
{
    if (view->mode != RADIO_MEMORY_YSF) return edit_dv(view, editor, pressed);
    YsfSettings *ysf = &view->memory_dmr.channel.ysf;
    uint8_t *dg = editor->cursor ? &ysf->tx_dg : &ysf->rx_dg;
    int digit = key_digit(pressed);
    if (!editor->editing) {
        if (pressed & KEY_BACK) return false;
        if (pressed & (KEY_UP | KEY_DOWN)) editor->cursor ^= 1u;
        if (!(pressed & KEY_MENU) && digit < 0) return true;
        editor->value = *dg;
        editor->digits = 0;
        editor->editing = true;
    } else if (pressed & KEY_BACK) {
        editor->editing = false;
    } else if (pressed & KEY_MENU) {
        if (*dg != editor->value) {
            *dg = (uint8_t)editor->value;
            request_dmr_profile(&view->memory_dmr);
        }
        editor->editing = false;
    } else if (pressed & (KEY_UP | KEY_DOWN)) {
        editor->value = (editor->value + ((pressed & KEY_UP) ? 1u : YSF_DG_MAX)) % (YSF_DG_MAX + 1u);
        editor->digits = 0;
    }
    if (digit >= 0 && editor->editing) {
        if (editor->digits != 1u) editor->digits = editor->value = 0;
        editor->value = editor->value * 10u + (unsigned)digit;
        ++editor->digits;
    }
    return true;
}

void draw_stream_options(const RadioView *view, const StreamEditor *editor)
{
    if (view->mode != RADIO_MEMORY_YSF) { draw_dv(view, editor); return; }
    const YsfSettings *ysf = &view->memory_dmr.channel.ysf;
    draw_header_bar(TR(STR_YSF_TEMP), 1, 1);
    for (unsigned i = 0; i < 2; ++i) {
        bool edit = editor->cursor == i && editor->editing;
        unsigned value = edit ? editor->value : i ? ysf->tx_dg : ysf->rx_dg;
        Line line = {0};
        line_text(&line, i ? "TX DG-ID " : "RX DG-ID ");
        line_char(&line, edit ? '<' : ' ');
        if (value < 10) line_char(&line, '0');
        line_number(&line, value);
        if (edit) line_char(&line, '>');
        else if (!i && !value) line_text(&line, " ALL");
        draw_line(16 + i * 16, &line);
        if (editor->cursor == i) lcd_highlight(16 + i * 16);
    }
    lcd_text(2, 48, view->memory_dmr.tx_permitted ? ysf->call : TR(STR_RX_ONLY_CHANNEL));
}

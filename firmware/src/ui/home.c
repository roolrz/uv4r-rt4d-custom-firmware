#include "ui.h"

enum {
    SIGNAL_X = 1, SIGNAL_BARS = 11, RSSI_X = 34,
    POWER_X = 84, LOCK_ICON_X = 92, SCAN_ICON_X = 100,
    STATUS_ICON_X = 2, STATUS_LABEL_X = 13, STATUS_Y = 49
};

typedef enum {
    ICON_NONE, ICON_RX, ICON_TX, ICON_BUSY, ICON_WAIT, ICON_WARNING,
    ICON_BLOCKED, ICON_SPEAKER, ICON_LOCK, ICON_SCAN
} HomeIcon;

static void draw_icon(unsigned x, unsigned y, HomeIcon icon)
{
    static const uint8_t rows[][8] = {
        [ICON_RX]      = {0x18, 0x18, 0x18, 0x18, 0xff, 0x7e, 0x3c, 0x18},
        [ICON_TX]      = {0x18, 0x3c, 0x7e, 0xff, 0x18, 0x18, 0x18, 0x18},
        [ICON_BUSY]    = {0x00, 0x00, 0x00, 0xa5, 0xa5, 0x00, 0x00, 0x00},
        [ICON_WAIT]    = {0x7e, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x7e},
        [ICON_WARNING] = {0x18, 0x24, 0x24, 0x5a, 0x5a, 0x81, 0x99, 0xff},
        [ICON_BLOCKED] = {0x3c, 0x42, 0x85, 0x89, 0x91, 0xa1, 0x42, 0x3c},
        [ICON_SPEAKER] = {0x08, 0x18, 0x39, 0x7b, 0x7b, 0x39, 0x18, 0x08},
        [ICON_LOCK]    = {0x3c, 0x42, 0x42, 0x7e, 0x7e, 0x66, 0x7e, 0x7e},
        [ICON_SCAN]    = {0x30, 0x70, 0xff, 0x30, 0x0c, 0xff, 0x0e, 0x0c}
    };
    for (unsigned row = 0; row < 8; ++row) {
        for (unsigned col = 0; col < 8; ++col) {
            if (rows[icon][row] & (0x80u >> col)) {
                lcd_rect(x + col, y + row, 1, 1);
            }
        }
    }
}

typedef enum {
    HOME_STANDBY, HOME_RECEIVE, HOME_TRANSMIT, HOME_BUSY, HOME_TUNING, HOME_DMR_START,
    HOME_KEYING, HOME_REPEATER_FAILED, HOME_SWITCHING, HOME_DMR_ERROR, HOME_RF_ERROR,
    HOME_TX_BLOCKED, HOME_RX_ONLY, HOME_MONITOR, HOME_SQL_OPEN, HOME_TONE_MUTED
} HomeStatus;

static void draw_status(HomeStatus status)
{
    static const struct {
        HomeIcon icon;
        UiStr text;
    } labels[] = {
        [HOME_STANDBY]         = {ICON_NONE,    STR_STATUS_STANDBY},
        [HOME_RECEIVE]         = {ICON_RX,      STR_STATUS_RX},
        [HOME_TRANSMIT]        = {ICON_TX,      STR_STATUS_TX},
        [HOME_BUSY]            = {ICON_BUSY,    STR_STATUS_BUSY},
        [HOME_TUNING]          = {ICON_WAIT,    STR_STATUS_TUNING},
        [HOME_DMR_START]       = {ICON_WAIT,    STR_STATUS_STARTING_DMR},
        [HOME_KEYING]          = {ICON_WAIT,    STR_STATUS_KEYING},
        [HOME_REPEATER_FAILED] = {ICON_WARNING, STR_STATUS_REPEATER_FAILED},
        [HOME_SWITCHING]       = {ICON_WAIT,    STR_STATUS_SWITCHING},
        [HOME_DMR_ERROR]       = {ICON_WARNING, STR_STATUS_RETRY_DMR},
        [HOME_RF_ERROR]        = {ICON_WARNING, STR_STATUS_RF_ERROR},
        [HOME_TX_BLOCKED]      = {ICON_BLOCKED, STR_STATUS_TX_BLOCKED},
        [HOME_RX_ONLY]         = {ICON_BLOCKED, STR_STATUS_RX_ONLY},
        [HOME_MONITOR]         = {ICON_SPEAKER, STR_STATUS_MONITOR},
        [HOME_SQL_OPEN]        = {ICON_SPEAKER, STR_STATUS_OPEN_SQUELCH},
        [HOME_TONE_MUTED]      = {ICON_NONE,    STR_STATUS_TONE_MUTED}
    };
    if (labels[status].icon != ICON_NONE) {
        draw_icon(STATUS_ICON_X, 53, labels[status].icon);
        lcd_text(STATUS_LABEL_X, STATUS_Y, TR(labels[status].text));
    } else {
        lcd_text(STATUS_ICON_X, STATUS_Y, TR(labels[status].text));
    }
}

static HomeStatus dmr_home_status(const DmrProfile *profile, const DmrStatus *dmr)
{
    if (dmr->repeater_failed) {
        return HOME_REPEATER_FAILED;
    }
    if (dmr->ptt_blocked) {
        return HOME_TX_BLOCKED;
    }
    switch (dmr->phase) {
    case DMR_ERROR: return HOME_DMR_ERROR;
    case DMR_TX_BIAS: return HOME_TUNING;
    case DMR_KEYING: return HOME_KEYING;
    case DMR_TX: return HOME_TRANSMIT;
    case DMR_LISTENING:
        if (dmr->call.state == HF_CALL_RX_START) {
            return HOME_RECEIVE;
        }
        if (dmr->busy) {
            return HOME_BUSY;
        }
        return profile->tx_permitted ? HOME_STANDBY : HOME_RX_ONLY;
    case DMR_IDLE:
    case DMR_STARTING:
    case DMR_RETUNING:
    case DMR_CONFIGURING: return HOME_DMR_START;
    default: return HOME_SWITCHING;
    }
}

static HomeStatus fm_home_status(const FmSettings *settings, const FmStatus *fm, bool monitoring)
{
    if (!fm->active || fm->frequency_10hz != settings->frequency_10hz) return HOME_TUNING;
    if (!fm->valid) return HOME_RF_ERROR;
    if (fm->transmitting) return HOME_TRANSMIT;
    if (fm->tx_blocked) return HOME_TX_BLOCKED;
    if (fm->carrier) return HOME_RECEIVE;
    if (fm->audio && monitoring) return HOME_MONITOR;
    if (fm->rf_carrier && !fm->audio) return HOME_TONE_MUTED;
    if (fm->audio) return HOME_SQL_OPEN;
    if (settings->receive_only) return HOME_RX_ONLY;
    return HOME_STANDBY;
}

static void draw_battery(BatteryStatus battery)
{
    lcd_rect(108, 3, 18, 1);
    lcd_rect(108, 12, 18, 1);
    lcd_rect(108, 4, 1, 8);
    lcd_rect(125, 4, 1, 8);
    lcd_rect(126, 6, 2, 4);
    if (!battery.valid) {
        lcd_rect(114, 7, 5, 1);
        return;
    }
    if (!battery.tx_allowed) {
        draw_icon(113, 4, ICON_WARNING);
        return;
    }
    static const uint16_t levels[] = {6200, 6800, 7250, 7700};
    for (unsigned i = 0; i < 4 && battery.mv >= levels[i]; ++i) {
        lcd_rect(110 + 4u * i, 5, 3, 6);
    }
}

/* Standard 11-bar VHF/UHF S-meter: S1..S9 (-141..-93 dBm in 6 dB steps), S9+10, S9+20. */
static unsigned dbm_to_s_bars(int dbm)
{
    static const int16_t thresholds[SIGNAL_BARS] = {
        -141, -135, -129, -123, -117, -111, -105, -99, -93, -83, -73
    };
    unsigned bars = 0;
    while (bars < SIGNAL_BARS && dbm >= thresholds[bars]) {
        ++bars;
    }
    return bars;
}

static void draw_s_meter(unsigned bars)
{
    for (unsigned i = 0; i < SIGNAL_BARS; ++i) {
        unsigned height = 2u + i;
        bool lit = i < bars;
        lcd_rect(SIGNAL_X + i * 3u, lit ? 14u - height : 13u, 2, lit ? height : 1u);
    }
}

static bool read_signal_dbm(const RadioView *view, const FmSettings *settings,
                            const HomeViewState *state, int *out_dbm)
{
    if (radio_is_hf(view->mode)) {
        if (state->dmr->phase == DMR_LISTENING && state->dmr->quality_valid) {
            unsigned quality = state->dmr->quality;
            int dbm = -141 + (int)(quality > 21u ? (quality - 21u) * 2u : 0u);
            *out_dbm = dbm > -40 ? -40 : dbm;
            return true;
        }
        return false;
    }
    const FmStatus *fm = state->fm;
    if (!fm->hf_aprs && fm->active && fm->valid && !fm->transmitting && fm->frequency_10hz == settings->frequency_10hz) {
        /* BK4819 REG 0x67 RSSI is 0.5 dB/LSB referenced to -160 dBm. */
        *out_dbm = (int)(fm->rssi / 2u) - 160;
        return true;
    }
    return false;
}

static void format_dbm(Line *line, bool valid, int dbm)
{
    if (!valid) {
        line_text(line, "--dBm");
        return;
    }
    if (dbm < 0) {
        line_char(line, '-');
        line_number(line, (uint32_t)(-dbm));
    } else {
        line_number(line, (uint32_t)dbm);
    }
    line_text(line, "dBm");
}

static void draw_signal(const RadioView *view, const FmSettings *settings, const HomeViewState *state)
{
    int dbm = -160;
    bool valid = read_signal_dbm(view, settings, state, &dbm);
    draw_s_meter(valid ? dbm_to_s_bars(dbm) : 0u);
    Line rssi = {0};
    format_dbm(&rssi, valid, dbm);
    lcd_text(RSSI_X, 0, rssi.text);
}

static const char *power_letter(FmPower power)
{
    return power == FM_POWER_ULTRA_LOW ? "U" : power == FM_POWER_HIGH ? "H" : "L";
}

static void draw_header(const RadioView *view, const FmSettings *settings, const HomeViewState *state)
{
    bool digital = radio_is_hf(view->mode);
    draw_signal(view, settings, state);
    FmPower power = digital ? dmr_power(view) : settings->power;
    lcd_text(POWER_X, 0, power_letter(power));
    if (follows_user(view)) {
        lcd_invert_rect(POWER_X, 1, 7, 13);
    }
    if (state->locked) {
        draw_icon(LOCK_ICON_X, 4, ICON_LOCK);
    }
    if (radio_is_vfo(view->mode) ? view->vfo.scan : view->memory_scan) {
        draw_icon(SCAN_ICON_X, 4, ICON_SCAN);
    }
    draw_battery(device_read_battery());
    lcd_rect(0, 15, 128, 1);
}

static void draw_side_badge(unsigned y, unsigned side)
{
    char label[] = {side ? 'B' : 'A', 0};
    lcd_text(2, y, label);
    lcd_invert_rect(1, y + 1u, 9, 13);
}

static void draw_frequency(const RadioView *view, const FmSettings *settings, const FmStatus *fm)
{
    Line line = {0};
    bool digital = view->mode == RADIO_VFO_DMR;
    uint32_t frequency = !digital && fm->transmitting && fm->frequency_10hz == settings->frequency_10hz &&
                         settings->tx_10hz ? settings->tx_10hz : settings->frequency_10hz;
    line_frequency(&line, frequency);
    lcd_frequency(4, 16, line.text);
    draw_side_badge(33, view->side);
    line = (Line){0};
    if (digital) {
        const DmrProfile *profile = active_dmr_profile(view);
        line_text(&line, "VFO DMR");
        lcd_text(12, 33, line.text);
        line = (Line){0};
        line_char(&line, 'T');
        line_number(&line, profile->channel.time_slot);
        if (profile->channel.color_code < 10u) {
            line_char(&line, 'C');
            line_number(&line, profile->channel.color_code);
        } else {
            line_char(&line, '/');
            line_number(&line, profile->channel.color_code);
        }
        lcd_right_text(126, 33, line.text);
    } else {
        line_text(&line, "VFO S");
        line_number(&line, settings->squelch);
        lcd_text(12, 33, line.text);
        line = (Line){0};
        line_step(&line, settings->step);
        lcd_right_text(126, 33, line.text);
    }
}

static void format_zone_slot(Line *line, const RadioView *view)
{
    if (view->zone_active) {
        line_char(line, 'Z');
        line_number(line, view->zone_index + 1u);
    } else {
        line_text(line, "ALL");
    }
    line_char(line, '/');
    line_slot(line, view->slot + 1u);
}

static void draw_channel_summary(const RadioView *view, const FmSettings *settings, bool digital)
{
    lcd_centered_text(16, 16, *view->channel.name ? view->channel.name : TR(STR_UNNAMED_CHANNEL));
    draw_side_badge(32, view->side);
    Line line = {0};
    format_zone_slot(&line, view);
    unsigned available = 112u - lcd_text_width(line.text);
    lcd_text(12, 32, line.text);

    line = (Line){0};
    if (view->mode == RADIO_MEMORY_YSF) {
        line_text(&line, view->memory_dmr.channel.tx_10hz == view->memory_dmr.channel.rx_10hz ?
                  "YSF DN" : "YSF RPT");
    } else if (radio_is_stream(view->mode)) {
        line_text(&line, stream_name(view->mode));
    } else if (digital) {
        line_text(&line, "DMR T");
        line_number(&line, view->channel.stock.time_slot);
        if (view->channel.stock.color_code < 10u) {
            line_char(&line, 'C');
            line_number(&line, view->channel.stock.color_code);
        } else {
            line_char(&line, '/');
            line_number(&line, view->channel.stock.color_code);
        }
    } else if (packet_active_mode() >= APRS_POSITION) {
        line_text(&line, "APRS");
    } else {
        RadioTone tone = settings->rx_tone.kind ? settings->rx_tone : settings->tx_tone;
        if (tone.kind) {
            line_text(&line, "FM ");
            line_tone(&line, tone);
        } else {
            line_text(&line, settings->narrow ? "FM-N" : "FM-W");
        }
    }
    if (lcd_text_width(line.text) > available) {
        line = (Line){0};
        if (radio_is_stream(view->mode)) {
            line_text(&line, stream_name(view->mode));
        } else if (digital) {
            line_text(&line, "DMR T");
            line_number(&line, view->channel.stock.time_slot);
        } else {
            line_tone(&line, settings->rx_tone.kind ? settings->rx_tone : settings->tx_tone);
        }
    }
    lcd_right_text(126, 32, line.text);
}

static void draw_softkeys(const char *left, const char *right)
{
    if (left && *left) {
        lcd_text(2, STATUS_Y, left);
    }
    if (right && *right) {
        lcd_right_text(126, STATUS_Y, right);
    }
}

static const char *compact_id(char id[DMR_ID_TEXT_SIZE], uint32_t packed)
{
    dmr_id_text(id, packed);
    while (*id == '0' && id[1]) ++id;
    return id;
}

void draw_reply(const Hf6853Call *call, bool group)
{
    char id[DMR_ID_TEXT_SIZE];
    draw_header_bar(TR(STR_REPLY), 1, 1);
    lcd_text(3, 16, TR(STR_CALL_PRIVATE));
    lcd_right_text(126, 16, compact_id(id, call->source));
    if (call->type == 2u) {
        lcd_text(3, 32, TR(STR_CALL_GROUP));
        lcd_right_text(126, 32, compact_id(id, call->destination));
    }
    lcd_highlight(group ? 32 : 16);
    lcd_text(2, 48, TR(STR_APPLY_TARGET));
}

/* Dedicated middle call stage while keeping the top status bar unchanged. */
static void draw_call_screen(const RadioView *view, const FmSettings *settings,
                             const HomeViewState *state, HomeStatus status, bool digital)
{
    draw_header(view, settings, state);
    Line line = {0};
    if (digital) {
        const DmrProfile *profile = active_dmr_profile(view);
        bool incoming = status == HOME_RECEIVE;
        bool failed = status == HOME_REPEATER_FAILED;
        char id[DMR_ID_TEXT_SIZE];
        dmr_id_text(id, incoming ? state->dmr->call.source : profile->contact_id);
        lcd_frequency(8, 16, id);

        draw_icon(2, 37, incoming ? ICON_RX : failed ? ICON_WARNING :
                         status == HOME_TRANSMIT ? ICON_TX : ICON_WAIT);
        line_text(&line, incoming ? TR(STR_CALL_INCOMING) :
                         failed ? TR(STR_STATUS_REPEATER_FAILED) :
                         status == HOME_TRANSMIT ? TR(STR_STATUS_TX) : TR(STR_STATUS_KEYING));
        if (incoming && state->dmr->call.type == 2u) {
            Line group = {0};
            line_text(&group, " TG");
            line_text(&group, compact_id(id, state->dmr->call.destination));
            if (lcd_text_width(line.text) + lcd_text_width(group.text) <= 96u)
                line_text(&line, group.text);
        }
        if (!incoming && !failed) {
            line_char(&line, ' ');
            line_text(&line, profile->contact_type != 1u ? TR(STR_CALL_GROUP) : TR(STR_CALL_PRIVATE));
        }
        lcd_text(13, 33, line.text);

        unsigned ts = incoming && state->dmr->rx_slot ? state->dmr->rx_slot : profile->channel.time_slot;
        if (ts) {
            lcd_right_text(126, 33, ts == 1u ? "T1" : "T2");
        }

        lcd_rect(0, 48, 128, 1);
        if (incoming) {
            if (state->locked) {
                lcd_text(2, STATUS_Y, TR(STR_HOLD_STAR_UNLOCK));
            } else {
                draw_softkeys(state->reply ? TR(STR_REPLY) : TR(STR_SOFTKEY_CALL), "A/B");
                lcd_centered_text(STATUS_Y, 16, TR(STR_MENU));
            }
        } else {
            lcd_centered_text(48, 16, TR(STR_CALL_RELEASE_PTT));
        }
        return;
    }

    /* FM / VFO active RX or TX stage with top status bar preserved. */
    bool incoming = status == HOME_RECEIVE;
    uint32_t freq = !incoming && settings->tx_10hz ? settings->tx_10hz : settings->frequency_10hz;
    line_frequency(&line, freq);
    lcd_frequency(4, 16, line.text);

    draw_icon(2, 37, incoming ? ICON_RX : ICON_TX);
    lcd_text(13, 33, incoming ? TR(STR_STATUS_RX) : TR(STR_STATUS_TX));
    RadioTone tone = incoming ? settings->rx_tone : settings->tx_tone;
    line = (Line){0};
    if (packet_active_mode() >= APRS_POSITION) {
        line_text(&line, "APRS");
    } else if (tone.kind) {
        line_tone(&line, tone);
    } else if (incoming) {
        line_text(&line, settings->narrow ? "FM-N" : "FM-W");
    }
    if (line.length) {
        lcd_right_text(126, 33, line.text);
    }
    lcd_rect(0, 48, 128, 1);
    if (incoming) {
        if (state->fm->valid && draw_packet_banner(STATUS_Y)) {
            return;
        }
        if (state->locked) {
            lcd_text(2, STATUS_Y, TR(STR_HOLD_STAR_UNLOCK));
        } else {
            draw_softkeys(TR(STR_SOFTKEY_DATA), "A/B");
            lcd_centered_text(STATUS_Y, 16, TR(STR_MENU));
        }
    } else {
        lcd_centered_text(48, 16, TR(STR_CALL_RELEASE_PTT));
    }
}

void draw_home(const RadioView *view, const HomeViewState *state)
{
    bool vfo = radio_is_vfo(view->mode);
    bool digital = radio_is_hf(view->mode);
    const FmSettings *settings = vfo || digital ? &view->vfo : &view->memory_fm;
    if (radio_is_stream(view->mode) && !*state->entry) {
        draw_header(view, settings, state);
        draw_channel_summary(view, settings, true);
        lcd_rect(0, 48, 128, 1);
        const DmrStatus *hf = state->dmr;
        const YsfSettings *ysf = &view->memory_dmr.channel.ysf;
        const char *status = state->notice;
        if (!status) {
            if (hf->stream_unavailable) status = view->mode == RADIO_MEMORY_YSF ? TR(STR_YSF_REQUIRED) : TR(STR_DV_REQUIRED);
            else if (hf->phase == DMR_ERROR) status = TR(STR_STATUS_RF_ERROR);
            else if (hf->ptt_blocked) status = hf->stream_rx_only ? TR(STR_YSF_RX_ONLY) : TR(STR_STATUS_TX_BLOCKED);
            else if (hf->phase == DMR_TX) status = TR(STR_STATUS_TX);
            else if (hf->phase == DMR_KEYING) status = TR(STR_STATUS_KEYING);
            else if (hf->phase != DMR_LISTENING) status = TR(STR_STATUS_TUNING);
            else if (hf->call.state == HF_CALL_RX_START)
                status = hf->stream_source[0] ? hf->stream_source : TR(STR_STATUS_RX);
            else if (state->locked) status = TR(STR_HOLD_STAR_UNLOCK);
        }
        if (status) lcd_text(2, STATUS_Y, status);
        else if (view->mode != RADIO_MEMORY_YSF) {
            const DvSettings *dv = &view->memory_dmr.channel.dv;
            Line line = {0};
            if (view->mode != RADIO_MEMORY_DSTAR) {
                line_text(&line, access_name(view->mode));
                if (view->mode == RADIO_MEMORY_P25) line_nac(&line, dv->access);
                else line_number(&line, dv->access);
                line_char(&line, ' ');
            }
            if (!view->memory_dmr.tx_permitted) line_text(&line, TR(STR_STATUS_RX_ONLY));
            else if (view->mode == RADIO_MEMORY_M17 || view->mode == RADIO_MEMORY_DSTAR)
                line_text(&line, dv->ur);
            else {
                line_text(&line, dv->individual ? "ID" : "TG");
                line_number(&line, dv->target);
            }
            lcd_text(2, STATUS_Y, line.text);
        } else {
            Line line = {0};
            line_text(&line, "DG R");
            if (ysf->rx_dg < 10u) line_char(&line, '0');
            line_number(&line, ysf->rx_dg);
            if (view->memory_dmr.tx_permitted) {
                line_text(&line, " T");
                if (ysf->tx_dg < 10u) line_char(&line, '0');
                line_number(&line, ysf->tx_dg);
            } else {
                line_char(&line, ' ');
                line_text(&line, TR(STR_STATUS_RX_ONLY));
            }
            lcd_text(2, STATUS_Y, line.text);
        }
        return;
    }
    HomeStatus status = digital ? dmr_home_status(active_dmr_profile(view), state->dmr) :
                                  fm_home_status(settings, state->fm, state->monitoring);

    bool active_call = !*state->entry && !state->notice &&
                       (status == HOME_RECEIVE || status == HOME_TRANSMIT ||
                        (digital && (status == HOME_KEYING || status == HOME_REPEATER_FAILED)));
    if (!digital && !*state->entry && !state->notice && !state->fm->transmitting &&
        !state->fm->tx_blocked && packet_popup_active()) {
        draw_header(view, settings, state);
        draw_packet_popup();
        return;
    }
    if (active_call) {
        draw_call_screen(view, settings, state, status, digital);
        return;
    }

    draw_header(view, settings, state);
    if (*state->entry) {
        lcd_frequency(4, 16, state->entry);
        lcd_text(2, 35, vfo ? TR(STR_ENTER_FREQ_MHZ) : TR(STR_ENTER_CHANNEL_NUM));
    } else if (vfo) {
        draw_frequency(view, settings, state->fm);
    } else {
        draw_channel_summary(view, settings, digital);
    }

    lcd_rect(0, 48, 128, 1);
    if (*state->entry) {
        draw_softkeys(TR(STR_SOFTKEY_OK), TR(STR_SOFTKEY_CANCEL));
        return;
    }
    if (state->notice && (!digital || state->dmr->phase != DMR_ERROR)) {
        lcd_text(2, STATUS_Y, state->notice);
        return;
    }
    if (!digital && state->fm->valid && !state->fm->transmitting && !state->fm->tx_blocked) {
        if (draw_packet_banner(STATUS_Y)) return;
    }
    if (status == HOME_STANDBY) {
        if (state->locked) {
            lcd_text(2, STATUS_Y, TR(STR_HOLD_STAR_UNLOCK));
        } else {
            bool scanning = vfo ? view->vfo.scan : view->memory_scan;
            const char *left = digital ? (state->reply ? TR(STR_REPLY) : TR(STR_SOFTKEY_CALL))
                                       : TR(STR_SOFTKEY_DATA);
            if (digital && !scanning) {
                const DmrProfile *target = active_dmr_profile(view);
                Line line = {0};
                char id[DMR_ID_TEXT_SIZE];
                const char *digits = compact_id(id, target->contact_id);
                if (target->contact_type == 4u) {
                    line_text(&line, "ALL");
                } else {
                    line_text(&line, target->contact_type == 1u ? "ID" : "TG");
                    line_text(&line, digits);
                }
                unsigned x = lcd_text_width(left) + 6u;
                /* Keep every ID digit between the two softkeys. */
                lcd_text(x, STATUS_Y, x + lcd_text_width(line.text) <= 104u ? line.text : digits);
            } else if (!vfo && !digital && !scanning) {
                Line line = {0};
                line_frequency(&line, settings->frequency_10hz);
                if (settings->tx_10hz && settings->tx_10hz != settings->frequency_10hz)
                    line_char(&line, settings->tx_10hz > settings->frequency_10hz ? '+' : '-');
                lcd_text(34, STATUS_Y, line.text);
            }
            draw_softkeys(left, scanning ? TR(STR_SOFTKEY_STOP) : "A/B");
        }
        return;
    }
    draw_status(status);
    if (status == HOME_RX_ONLY && !state->locked) {
        lcd_right_text(126, STATUS_Y, "A/B");
    }
}

#include "ui.h"

enum {
    POWER_X = 62, LOCK_ICON_X = 71, SCAN_ICON_X = 79, SIGNAL_X = 88,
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
    HOME_KEYING, HOME_SWITCHING, HOME_DMR_ERROR, HOME_RF_ERROR, HOME_TX_BLOCKED,
    HOME_RX_ONLY, HOME_MONITOR, HOME_SQL_OPEN, HOME_TONE_MUTED
} HomeStatus;

static void draw_status(HomeStatus status)
{
    static const struct {
        HomeIcon icon;
        UiStr text;
    } labels[] = {
        [HOME_STANDBY]    = {ICON_NONE,    STR_STATUS_STANDBY},
        [HOME_RECEIVE]    = {ICON_RX,      STR_STATUS_RX},
        [HOME_TRANSMIT]   = {ICON_TX,      STR_STATUS_TX},
        [HOME_BUSY]       = {ICON_BUSY,    STR_STATUS_BUSY},
        [HOME_TUNING]     = {ICON_WAIT,    STR_STATUS_TUNING},
        [HOME_DMR_START]  = {ICON_WAIT,    STR_STATUS_STARTING_DMR},
        [HOME_KEYING]     = {ICON_WAIT,    STR_STATUS_KEYING},
        [HOME_SWITCHING]  = {ICON_WAIT,    STR_STATUS_SWITCHING},
        [HOME_DMR_ERROR]  = {ICON_WARNING, STR_STATUS_RETRY_DMR},
        [HOME_RF_ERROR]   = {ICON_WARNING, STR_STATUS_RF_ERROR},
        [HOME_TX_BLOCKED] = {ICON_BLOCKED, STR_STATUS_TX_BLOCKED},
        [HOME_RX_ONLY]    = {ICON_BLOCKED, STR_STATUS_RX_ONLY},
        [HOME_MONITOR]    = {ICON_SPEAKER, STR_STATUS_MONITOR},
        [HOME_SQL_OPEN]   = {ICON_SPEAKER, STR_STATUS_OPEN_SQUELCH},
        [HOME_TONE_MUTED] = {ICON_NONE,    STR_STATUS_TONE_MUTED}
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

static void draw_signal_bars(unsigned bars)
{
    for (unsigned i = 0; i < 5; ++i) {
        unsigned height = 3u + 2u * i;
        bool lit = i < bars;
        lcd_rect(SIGNAL_X + i * 4u, lit ? 13u - height : 12u, 3, lit ? height : 1u);
    }
}

static void draw_signal(const RadioView *view, const FmSettings *settings, const HomeViewState *state)
{
    if (view->mode == RADIO_MEMORY_DMR) {
        if (state->dmr->phase == DMR_LISTENING && state->dmr->quality_valid) {
            unsigned quality = state->dmr->quality;
            unsigned level = quality > 21u ? (quality - 21u) / 2u : 0u;
            draw_signal_bars(level >= 18u ? 5u : (level * 5u + 17u) / 18u);
            return;
        }
    } else {
        const FmStatus *fm = state->fm;
        if (fm->active && fm->valid && !fm->transmitting && fm->frequency_10hz == settings->frequency_10hz) {
            /* Relative BK4819 REG67 levels. */
            static const uint16_t thresholds[] = {40, 88, 152, 200, 264};
            unsigned bars = 0;
            while (bars < 5 && fm->rssi >= thresholds[bars]) {
                ++bars;
            }
            draw_signal_bars(bars);
            return;
        }
    }
    /* A dash marks unavailable measurements. */
    lcd_rect(SIGNAL_X + 5u, 8, 9, 1);
}

static void draw_header(const RadioView *view, const FmSettings *settings, const HomeViewState *state)
{
    bool digital = view->mode == RADIO_MEMORY_DMR;
    char side[] = {view->side ? 'B' : 'A', 0};
    lcd_text(2, 0, side);
    if (view->mode == RADIO_VFO) {
        lcd_text(6, 0, " FM VFO");
    } else {
        lcd_text(digital ? 5 : 6, 0, digital ? " DMR" : " FM");
        Line slot = {0};
        line_slot(&slot, view->slot + 1u);
        lcd_text(digital ? 33 : 28, 0, slot.text);
    }
    FmPower power = digital ? dmr_power(view) : settings->power;
    lcd_text(POWER_X, 0, power == FM_POWER_ULTRA_LOW ? "U" : power == FM_POWER_HIGH ? "H" : "L");
    if (follows_user(view)) lcd_invert_rect(POWER_X, 1, 7, 13);
    lcd_invert_rect(1, 1, 9, 13);
    if (state->locked) {
        draw_icon(LOCK_ICON_X, 4, ICON_LOCK);
    }
    if (view->mode == RADIO_VFO ? view->vfo.scan : view->memory_scan) {
        draw_icon(SCAN_ICON_X, 4, ICON_SCAN);
    }
    draw_signal(view, settings, state);
    draw_battery(device_read_battery());
    lcd_rect(0, 15, 128, 1);
}

static void draw_frequency(const FmSettings *settings, const FmStatus *fm)
{
    Line line = {0};
    uint32_t frequency = fm->transmitting && fm->frequency_10hz == settings->frequency_10hz &&
                         settings->tx_10hz ? settings->tx_10hz : settings->frequency_10hz;
    line_frequency(&line, frequency);
    lcd_frequency(4, 16, line.text);
    line = (Line){0};
    line_text(&line, TR(STR_HOME_SQL_PREFIX));
    line_number(&line, settings->squelch);
    draw_line(34, &line);
    line_step(&line, settings->step);
    lcd_right_text(126, 34, line.text);
}

static void draw_channel_summary(const RadioView *view, const FmSettings *settings, bool digital)
{
    lcd_centered_text(16, 16, *view->channel.name ? view->channel.name : TR(STR_UNNAMED_CHANNEL));
    uint32_t rx = digital ? view->channel.stock.rx_10hz : settings->frequency_10hz;
    uint32_t tx = digital ? view->channel.stock.tx_10hz : settings->tx_10hz;
    Line line = {0};
    line_frequency(&line, rx);
    if (tx && tx != rx) {
        line_char(&line, tx > rx ? '+' : '-');
    }
    draw_line(32, &line);
    if (digital) {
        line_char(&line, 'T');
        line_number(&line, view->channel.stock.time_slot);
        line_text(&line, " C");
        line_number(&line, view->channel.stock.color_code);
    } else {
        RadioTone tone = settings->rx_tone.kind ? settings->rx_tone : settings->tx_tone;
        if (tone.kind) {
            line_tone(&line, tone);
        } else {
            line_text(&line, settings->narrow ? "FM-N" : "FM-W");
        }
    }
    lcd_right_text(126, 32, line.text);
}

static void draw_call(const DmrStatus *dmr)
{
    char id[DMR_ID_TEXT_SIZE];
    if (dmr->rx_slot) {
        lcd_text(46, STATUS_Y, dmr->rx_slot == 1u ? "T1" : "T2");
    }
    dmr_id_text(id, dmr->call.source);
    lcd_text(68, STATUS_Y, id);
}

void draw_home(const RadioView *view, const HomeViewState *state)
{
    bool vfo = view->mode == RADIO_VFO;
    bool digital = view->mode == RADIO_MEMORY_DMR;
    const FmSettings *settings = vfo || digital ? &view->vfo : &view->memory_fm;
    draw_header(view, settings, state);
    if (*state->entry) {
        lcd_frequency(4, 16, state->entry);
        lcd_text(2, 35, vfo ? TR(STR_ENTER_FREQ_MHZ) : TR(STR_ENTER_CHANNEL_NUM));
    } else if (vfo) {
        draw_frequency(settings, state->fm);
    } else {
        draw_channel_summary(view, settings, digital);
    }

    lcd_rect(0, 48, 128, 1);
    if (*state->entry || (state->notice && (!digital || state->dmr->phase != DMR_ERROR))) {
        lcd_text(2, STATUS_Y, *state->entry ? TR(STR_OK_BACK) : state->notice);
        return;
    }
    HomeStatus status = digital ? dmr_home_status(&view->memory_dmr, state->dmr) :
                                  fm_home_status(settings, state->fm, state->monitoring);
    if (!digital && state->fm->valid && !state->fm->transmitting && !state->fm->tx_blocked) {
        if (draw_packet_banner(STATUS_Y)) return;
    }
    draw_status(status);
    if (digital && status == HOME_RECEIVE) {
        draw_call(state->dmr);
    }
}

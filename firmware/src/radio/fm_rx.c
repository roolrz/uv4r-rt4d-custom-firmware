#include "fm_rx.h"

#include "board.h"
#include "FreeRTOS.h"
#include "task.h"

typedef struct {
    uint8_t reg;
    uint16_t value;
} BkRegister;

enum { PA_CTL_ENABLE = 0x0080, PA_DRIVE_STOCK = 0x007f, PA_DRIVE_MIN = 0x0040 };

static void bk_update(uint8_t reg, uint16_t mask, uint16_t value)
{
    board_bk_write(reg, (board_bk_read(reg) & ~mask) | value);
}

static void receiver_enable(void)
{
    /* Stock 0x08004404. */
    board_bk_write(0x37, 0x1f0f);
    vTaskDelay(pdMS_TO_TICKS(10) + 1);
    board_bk_write(0x30, 0x0200);
    board_bk_write(0x30, 0xbff1);
}

static void configure_tone(RadioTone tone)
{
    /* Stock 0x08003814 writes the same code for receive and transmit. */
    switch (tone.kind) {
    case TONE_NONE:
        board_bk_write(0x51, 0);
        break;
    case TONE_CTCSS:
        board_bk_write(0x51, 0x9041);
        board_bk_write(0x07, (uint16_t)(tone.value * 413u / 200u));
        break;
    case TONE_DCS:
    case TONE_DCS_REVERSE: {
        uint32_t word = radio_tone_dcs_word(tone);
        board_bk_write(0x51, tone.kind == TONE_DCS ? 0x802a : 0xa02a);
        board_bk_write(0x07, 0x0ad7);
        board_bk_write(0x08, word & 0x0fff);
        board_bk_write(0x08, 0x8000u | (word >> 12));
        break;
    }
    }
}

static void apply_af_calibration(const uint8_t header[FM_CAL_HEADER_SIZE])
{
    /* RX filter tables and calls from 0x08003540 and 0x08004288. */
    static const uint16_t filters[][2] = {
        {0x8bd7, 0x3507}, {0x8aed, 0x35e1}, {0x8a96, 0x3606}, {0x8908, 0x3779},
        {0x8dde, 0x335a}, {0x8eb3, 0x32ba}, {0x8f88, 0x3201}, {0x8be3, 0x352d}
    };
    static const uint16_t single[] = {0xe61c, 0xdf22, 0xd42d, 0xcc35, 0xfa02, 0xf50b};
    unsigned low = header[10] < 7 ? header[10] : 7;
    unsigned high = header[8] < 7 ? header[8] : 7;
    board_bk_write(0x75, single[header[11] < 5 ? header[11] : 5]);
    board_bk_write(0x54, filters[low][0]);
    board_bk_write(0x55, filters[low][1]);
    board_bk_write(0x74, single[header[9] < 5 ? header[9] : 5]);
    board_bk_write(0x44, filters[high][0]);
    board_bk_write(0x45, filters[high][1]);
}

static void receiver_initialize(const FmCalibration *calibration)
{
    /* Stock 0x0801D860(1), BK reset and fixed AGC at 0x08004214 and 0x08003630. */
    static const BkRegister startup[] = {
        {0x00, 0x0000}, {0x37, 0x1d0f}, {0x13, 0x03be}, {0x12, 0x037b},
        {0x11, 0x027b}, {0x10, 0x007a}, {0x14, 0x0019}, {0x49, 0x2a38},
        {0x7b, 0x8420}, {0x33, 0x0100}, {0x34, 0x0000}, {0x35, 0x0000},
        {0x1e, 0x4c58}, {0x1f, 0xa656}, {0x3e, 0xa037}, {0x7d, 0xe950},
        {0x26, 0x13a0}
    };
    board_speaker_mute(true);
    board_bk_bus_enable();
    vTaskDelay(pdMS_TO_TICKS(20) + 1);
    board_bk_write(0, 0x8000);
    vTaskDelay(pdMS_TO_TICKS(10) + 1);
    for (unsigned i = 0; i < sizeof startup / sizeof startup[0]; ++i) {
        board_bk_write(startup[i].reg, startup[i].value);
    }
    apply_af_calibration(calibration->header);
    receiver_enable();
    board_bk_write(0x71, 0x0000);
    board_bk_write(0x71, 0x68dc);
    bk_update(0x31, 0x0002, 0);
    board_bk_write(0x47, 0x6040);
    board_route_analog();
}

static bool receiver_tune(const FmSettings *settings, const FmCalibration *calibration,
                          const FmTuning *tuning)
{
    /* FM with carrier squelch, based on stock 0x0801AD8C / 0x08004078. */
    static const uint8_t glitch[FM_SQL_MAX + 1] = {30,50,70,90,110,130,150,170,190,210,255};
    board_speaker_mute(true);
    board_bk_write(0x47, 0x6040);
    board_bk_write(0x43, settings->narrow ? 0x4048 : 0x3028);
    bk_update(0x31, 0x0008, 0);
    board_bk_write(0x28, 0x6b38);
    board_bk_write(0x29, 0xab40);
    uint16_t lo = (uint16_t)tuning->frequency_10hz;
    uint16_t hi = (uint16_t)(tuning->frequency_10hz >> 16);
    board_bk_write(0x38, lo);
    board_bk_write(0x39, hi);
    configure_tone(settings->rx_tone);
    uint8_t threshold = glitch[calibration->glitch_level % sizeof glitch];
    board_bk_write(0x4d, 0xa000u + threshold);
    board_bk_write(0x4e, 0x6f00u + threshold);
    board_bk_write(0x4f, tuning->noise_threshold);
    board_bk_write(0x78, tuning->rssi_threshold);
    bk_update(0x73, 0x0010, 0);
    receiver_enable();
    bk_update(0x33, 0x003e, tuning->uhf ? 0x0010 : 0x0002);
    return board_bk_read(0x38) == lo && board_bk_read(0x39) == hi;
}

static bool tone_changed(RadioTone previous, RadioTone current)
{
    return previous.kind != current.kind || previous.value != current.value ||
           previous.alternate_word != current.alternate_word;
}

static void receiver_audio(const FmCalibration *calibration, bool enabled)
{
    if (enabled) {
        /* Stock 0x0800442C applies the AF gain via 0x08004A0C. */
        uint16_t gain = 0xb00fu + ((uint16_t)calibration->af_gain << 4);
        uint16_t revision = board_bk_read(0x01);
        if (revision == 2 || revision == 3 || revision == 6 || revision == 7) {
            gain -= 3;
        }
        board_bk_write(0x48, gain);
    }
    board_bk_write(0x47, enabled ? 0x6140 : 0x6040);
    board_speaker_mute(!enabled);
}

static uint16_t pa_drive(FmPower power)
{
    return power == FM_POWER_ULTRA_LOW ? PA_DRIVE_MIN : PA_DRIVE_STOCK;
}

static void transmitter_off(FmPower power)
{
    board_bk_write(0x36, pa_drive(power));
    bk_update(0x33, 0x002c, 0);
    board_bk_write(0x30, 0x0200);
    board_bk_write(0x47, 0x6040);
}

static bool transmitter_on(const FmCalibration *calibration, const FmSettings *settings)
{
    FmSettings tx = *settings;
    tx.frequency_10hz = settings->tx_10hz ? settings->tx_10hz : settings->frequency_10hz;
    FmTuning tuning;
    if ((unsigned)settings->power >= FM_POWER_COUNT ||
        !fm_tuning(calibration, &tx, &tuning) || !radio_tone_valid(settings->tx_tone) ||
        tuning.pa == 0 || tuning.pa > 63 || tuning.deviation == 0 || tuning.deviation == 0xffffu) {
        return false;
    }
    /* Stock 0x080046C4, 0x08004680 and 0x08004370. Arm PA only after readback and a live PTT check. */
    board_speaker_mute(true);
    transmitter_off(settings->power);
    bk_update(0x33, 0x003e, 0);
    uint16_t lo = (uint16_t)tuning.frequency_10hz;
    uint16_t hi = (uint16_t)(tuning.frequency_10hz >> 16);
    board_bk_write(0x38, lo);
    board_bk_write(0x39, hi);
    if (board_bk_read(0x38) != lo || board_bk_read(0x39) != hi) {
        return false;
    }
    configure_tone(settings->tx_tone);
    board_bk_write(0x47, 0x6140);
    board_bk_write(0x7d, 0xe940u + calibration->mic_gain);
    board_bk_write(0x40, tuning.deviation);
    bk_update(0x73, 0x0010, 0);
    board_bk_write(0x37, 0x1d0f);
    vTaskDelay(pdMS_TO_TICKS(10) + 1);
    if (!board_ptt_pressed()) {
        return false;
    }
    board_bk_write(0x52, 0x028f);
    board_bk_write(0x30, 0x0200);
    board_bk_write(0x30, 0xc1fe);
    board_tx_band(tuning.uhf);
    bk_update(0x33, 0x003e, tuning.uhf ? 0x0028 : 0x000c);
    /* Ultra low keeps the calibrated low-power bias and reduces both BK4819 gain stages.
     * The drive was set before opening the RF path. Antenna power is board-dependent. */
    board_bk_write(0x36, (uint16_t)(pa_drive(settings->power) | PA_CTL_ENABLE | (uint16_t)tuning.pa << 10));
    return true;
}

void fm_rx_update(FmReceiver *receiver, const FmCalibration *calibration,
                  const FmSettings *settings, bool enabled, bool monitor, bool ptt, bool tx_allowed)
{
    FmStatus *status = &receiver->status;
    bool tune_changed = !status->active || settings->frequency_10hz != receiver->settings.frequency_10hz ||
        settings->narrow != receiver->settings.narrow || settings->squelch != receiver->settings.squelch ||
        tone_changed(receiver->settings.rx_tone, settings->rx_tone);
    if (!enabled) {
        if (status->active) {
            if (status->transmitting) {
                transmitter_off(receiver->settings.power);
            }
            board_speaker_mute(true);
            board_route_digital();
            *status = (FmStatus){0};
        }
        receiver->ptt_latched = ptt;
        return;
    }

    uint32_t now = xTaskGetTickCount();
    bool retry_tune = status->active && !status->valid && now - status->tuned_at >= 250u;
    if (status->transmitting) {
        if (ptt && tx_allowed && !settings->scan && !tune_changed &&
            settings->power == receiver->settings.power &&
            (settings->tx_limit_ms == 0 || now - receiver->tx_started < settings->tx_limit_ms)) {
            return;
        }
        transmitter_off(receiver->settings.power);
        tune_changed = true;
        receiver->ptt_latched = ptt;
    }
    if (tune_changed || retry_tune) {
        FmTuning tuning;
        if (!fm_tuning(calibration, settings, &tuning) || !radio_tone_valid(settings->rx_tone)) {
            if (status->active) {
                board_speaker_mute(true);
                board_route_digital();
                *status = (FmStatus){0};
            }
            receiver->ptt_latched = ptt;
            return;
        }
        if (!status->active || retry_tune) {
            receiver_initialize(calibration);
        }
        bool valid = receiver_tune(settings, calibration, &tuning);
        now = xTaskGetTickCount();
        *status = (FmStatus){.frequency_10hz = settings->frequency_10hz,
                             .tuned_at = now, .active = true, .valid = valid};
        receiver->settings = *settings;
        receiver->last_sample = now;
        receiver->ptt_latched = ptt || board_ptt_pressed();
    }

    if (ptt && !receiver->ptt_latched) {
        receiver->ptt_latched = true;
        uint16_t detector = board_bk_read(0x0c);
        bool carrier = (detector & 0x0002u) != 0;
        /* Stock 0x0800988E blocks on carrier in mode 1, 0x0800444A on open RX in mode 2. */
        bool busy = carrier && (settings->tx_admit != 2 || radio_tone_matches(settings->rx_tone, detector));
        if (status->valid && tx_allowed && calibration->from_flash && !settings->scan &&
            (!settings->tx_admit || !busy)) {
            status->transmitting = transmitter_on(calibration, settings);
            status->audio = false;
            status->rf_carrier = false;
            status->carrier = false;
            receiver->tx_started = xTaskGetTickCount();
            if (status->transmitting) {
                receiver->settings.power = settings->power;
                return;
            }
            FmTuning tuning;
            transmitter_off(settings->power);
            status->valid = fm_tuning(calibration, settings, &tuning) &&
                            receiver_tune(settings, calibration, &tuning);
            status->tuned_at = xTaskGetTickCount();
            receiver->last_sample = status->tuned_at;
            now = status->tuned_at;
        }
        status->tx_blocked = true;
    } else if (!ptt && !board_ptt_pressed()) {
        receiver->ptt_latched = false;
        status->tx_blocked = false;
    }
    if (!status->valid || now - status->tuned_at < 40u || now - receiver->last_sample < 20u) {
        return;
    }
    receiver->last_sample = now;
    status->rssi = board_bk_read(0x67) & 0x01ff;
    uint16_t detector = board_bk_read(0x0c);
    status->tone_match = radio_tone_matches(settings->rx_tone, detector);
    status->rf_carrier = (detector & 0x0002u) != 0;
    status->carrier = status->rf_carrier && status->tone_match;
    bool audio = monitor || (status->tone_match && (status->carrier || settings->squelch == 0));
    if (audio != status->audio) {
        receiver_audio(calibration, audio);
        status->audio = audio;
    }
}

#include "fm_rx.h"
#include "bk4819.h"

#include "board.h"
#include "FreeRTOS.h"
#include "task.h"

typedef struct {
    uint8_t reg;
    uint16_t value;
} BkRegister;

static void bk_update(uint8_t reg, uint16_t mask, uint16_t value)
{
    board_bk_write(reg, (board_bk_read(reg) & ~mask) | value);
}

static void receiver_enable(void)
{
    /* Stock 0x08004404. */
    board_bk_write(BK_REG_POWER, BK_POWER_RX);
    vTaskDelay(pdMS_TO_TICKS(10) + 1);
    board_bk_write(BK_REG_ENABLE, BK_ENABLE_IDLE);
    board_bk_write(BK_REG_ENABLE, BK_ENABLE_RX);
}

static void configure_tone(RadioTone tone)
{
    /* Stock 0x08003814 writes the same code for receive and transmit. */
    switch (tone.kind) {
    case TONE_NONE:
        board_bk_write(BK_REG_SUBAUDIO, 0);
        break;
    case TONE_CTCSS:
        board_bk_write(BK_REG_SUBAUDIO, BK_SUBAUDIO_CTCSS);
        board_bk_write(BK_REG_SUBAUDIO_FREQ, (uint16_t)(tone.value * 413u / 200u));
        break;
    case TONE_DCS:
    case TONE_DCS_REVERSE: {
        uint32_t word = radio_tone_dcs_word(tone);
        board_bk_write(BK_REG_SUBAUDIO, tone.kind == TONE_DCS ? BK_SUBAUDIO_DCS : BK_SUBAUDIO_DCS_REVERSE);
        board_bk_write(BK_REG_SUBAUDIO_FREQ, BK_DCS_RATE);
        board_bk_write(BK_REG_DCS_CODE, word & BK_DCS_HALF_MASK);
        board_bk_write(BK_REG_DCS_CODE, BK_DCS_HIGH_WORD | (word >> BK_DCS_HALF_BITS));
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
    enum {
        LAST_PAIR = sizeof filters / sizeof filters[0] - 1,
        LAST_SINGLE = sizeof single / sizeof single[0] - 1
    };
    unsigned low = header[FM_CAL_LOW_PAIR] < LAST_PAIR ? header[FM_CAL_LOW_PAIR] : LAST_PAIR;
    unsigned high = header[FM_CAL_HIGH_PAIR] < LAST_PAIR ? header[FM_CAL_HIGH_PAIR] : LAST_PAIR;
    board_bk_write(BK_REG_AF_LOW_SINGLE,
                   single[header[FM_CAL_LOW_SINGLE] < LAST_SINGLE ? header[FM_CAL_LOW_SINGLE] : LAST_SINGLE]);
    board_bk_write(BK_REG_AF_LOW_A, filters[low][0]);
    board_bk_write(BK_REG_AF_LOW_B, filters[low][1]);
    board_bk_write(BK_REG_AF_HIGH_SINGLE,
                   single[header[FM_CAL_HIGH_SINGLE] < LAST_SINGLE ? header[FM_CAL_HIGH_SINGLE] : LAST_SINGLE]);
    board_bk_write(BK_REG_AF_HIGH_A, filters[high][0]);
    board_bk_write(BK_REG_AF_HIGH_B, filters[high][1]);
}

static void receiver_initialize(const FmCalibration *calibration)
{
    /* Stock 0x0801D860(1), BK reset and fixed AGC at 0x08004214 and 0x08003630. */
    static const BkRegister startup[] = {
        {BK_REG_RESET, 0x0000},
        {BK_REG_POWER, BK_POWER_DEFAULT},
        {BK_REG_AGC_GAIN_3, 0x03be},
        {BK_REG_AGC_GAIN_2, 0x037b},
        {BK_REG_AGC_GAIN_1, 0x027b},
        {BK_REG_AGC_GAIN_0, 0x007a},
        {BK_REG_AGC_GAIN_4, 0x0019},
        {BK_REG_AGC_THRESHOLD, 0x2a38},
        {BK_REG_STOCK_7B, 0x8420},
        {BK_REG_GPIO, 0x0100},
        {BK_REG_GPIO_MUX_4_6, 0x0000},
        {BK_REG_GPIO_MUX_0_3, 0x0000},
        {BK_REG_STOCK_1E, 0x4c58},
        {BK_REG_PLL, 0xa656},
        {BK_REG_BAND_THRESHOLD, 0xa037},
        {BK_REG_MIC_GAIN, 0xe950},
        {BK_REG_STOCK_26, 0x13a0}
    };
    board_speaker_mute(true);
    board_bk_bus_enable();
    vTaskDelay(pdMS_TO_TICKS(20) + 1);
    board_bk_write(BK_REG_RESET, BK_RESET_ASSERT);
    vTaskDelay(pdMS_TO_TICKS(10) + 1);
    for (unsigned i = 0; i < sizeof startup / sizeof startup[0]; ++i) {
        board_bk_write(startup[i].reg, startup[i].value);
    }
    apply_af_calibration(calibration->header);
    receiver_enable();
    board_bk_write(BK_REG_TONE1_FREQ, 0x0000);
    board_bk_write(BK_REG_TONE1_FREQ, BK_TONE1_DEFAULT);
    bk_update(BK_REG_FEATURES, BK_SCRAMBLE_ENABLE, 0);
    board_bk_write(BK_REG_AF_OUTPUT, BK_AF_MUTE);
    board_route_analog();
}

static bool receiver_tune(const FmSettings *settings, const FmCalibration *calibration,
                          const FmTuning *tuning, FmStatus *status)
{
    /* FM with carrier squelch, based on stock 0x0801AD8C / 0x08004078. */
    static const uint8_t glitch[FM_SQL_MAX + 1] = {30,50,70,90,110,130,150,170,190,210,255};
    board_speaker_mute(true);
    board_bk_write(BK_REG_AF_OUTPUT, BK_AF_MUTE);
    board_bk_write(BK_REG_BANDWIDTH, settings->narrow ? BK_BW_NARROW : BK_BW_WIDE);
    bk_update(BK_REG_FEATURES, BK_COMPANDER_ENABLE, 0);
    board_bk_write(BK_REG_EXPANDER, BK_EXPANDER_DEFAULT);
    board_bk_write(BK_REG_COMPRESSOR, BK_COMPRESSOR_DEFAULT);
    uint16_t lo = (uint16_t)tuning->frequency_10hz;
    uint16_t hi = (uint16_t)(tuning->frequency_10hz >> 16);
    board_bk_write(BK_REG_FREQ_LOW, lo);
    board_bk_write(BK_REG_FREQ_HIGH, hi);
    configure_tone(settings->rx_tone);
    uint8_t threshold = glitch[calibration->glitch_level % sizeof glitch];
    board_bk_write(BK_REG_GLITCH_0, BK_GLITCH_0_BASE + threshold);
    board_bk_write(BK_REG_GLITCH_1, BK_GLITCH_1_BASE + threshold);
    board_bk_write(BK_REG_NOISE_THRESHOLD, tuning->noise_threshold);
    board_bk_write(BK_REG_RSSI_THRESHOLD, tuning->rssi_threshold);
    bk_update(BK_REG_AFC, BK_AFC_DISABLE, 0);
    receiver_enable();
    bk_update(BK_REG_GPIO, BK_ROUTE_MASK, tuning->uhf ? BK_ROUTE_UHF_RX : BK_ROUTE_VHF_RX);
    uint16_t actual_lo = board_bk_read(BK_REG_FREQ_LOW);
    uint16_t actual_hi = board_bk_read(BK_REG_FREQ_HIGH);
    status->expected_10hz = tuning->frequency_10hz;
    status->readback_10hz = ((uint32_t)actual_hi << 16) | actual_lo;
    return status->readback_10hz == status->expected_10hz;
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
        uint16_t gain = BK_AF_GAIN_BASE + ((uint16_t)calibration->af_gain << BK_AF_GAIN_SHIFT);
        uint16_t revision = board_bk_read(BK_REG_REVISION);
        if (revision == 2 || revision == 3 || revision == 6 || revision == 7) {
            gain -= 3;
        }
        board_bk_write(BK_REG_AF_GAIN, gain);
    }
    board_bk_write(BK_REG_AF_OUTPUT, enabled ? BK_AF_FM : BK_AF_MUTE);
    board_speaker_mute(!enabled);
}

static uint16_t pa_drive(FmPower power)
{
    return power == FM_POWER_ULTRA_LOW ? BK_PA_DRIVE_MIN : BK_PA_DRIVE_STOCK;
}

static void transmitter_off(FmPower power)
{
    board_bk_write(BK_REG_PA, pa_drive(power));
    bk_update(BK_REG_GPIO, BK_TX_ROUTE_MASK, 0);
    board_bk_write(BK_REG_ENABLE, BK_ENABLE_IDLE);
    board_bk_write(BK_REG_AF_OUTPUT, BK_AF_MUTE);
}

static bool transmitter_on(const FmCalibration *calibration, const FmSettings *settings, bool packet)
{
    FmSettings tx = *settings;
    tx.frequency_10hz = settings->tx_10hz ? settings->tx_10hz : settings->frequency_10hz;
    FmTuning tuning;
    if ((unsigned)settings->power >= FM_POWER_COUNT ||
        !fm_tuning(calibration, &tx, &tuning) || !radio_tone_valid(settings->tx_tone) ||
        tuning.pa == 0 || tuning.pa > 63 || tuning.deviation == 0 || tuning.deviation == UINT16_MAX) {
        return false;
    }
    /* Stock 0x080046C4, 0x08004680 and 0x08004370. Arm PA only after readback and a live PTT check. */
    board_speaker_mute(true);
    transmitter_off(settings->power);
    bk_update(BK_REG_GPIO, BK_ROUTE_MASK, 0);
    uint16_t lo = (uint16_t)tuning.frequency_10hz;
    uint16_t hi = (uint16_t)(tuning.frequency_10hz >> 16);
    board_bk_write(BK_REG_FREQ_LOW, lo);
    board_bk_write(BK_REG_FREQ_HIGH, hi);
    if (board_bk_read(BK_REG_FREQ_LOW) != lo || board_bk_read(BK_REG_FREQ_HIGH) != hi) {
        return false;
    }
    configure_tone(settings->tx_tone);
    board_bk_write(BK_REG_AF_OUTPUT, BK_AF_FM);
    board_bk_write(BK_REG_MIC_GAIN, BK_MIC_GAIN_BASE + calibration->mic_gain);
    board_bk_write(BK_REG_DEVIATION, tuning.deviation);
    bk_update(BK_REG_AFC, BK_AFC_DISABLE, 0);
    board_bk_write(BK_REG_POWER, BK_POWER_DEFAULT);
    vTaskDelay(pdMS_TO_TICKS(10) + 1);
    if (!board_ptt_pressed()) {
        return false;
    }
    board_bk_write(BK_REG_CTCSS_DETECT, BK_CTCSS_THRESHOLDS);
    board_bk_write(BK_REG_ENABLE, BK_ENABLE_IDLE);
    board_bk_write(BK_REG_ENABLE, packet ? BK_ENABLE_TX & ~BK_MIC_ADC : BK_ENABLE_TX);
    board_tx_band(tuning.uhf);
    bk_update(BK_REG_GPIO, BK_ROUTE_MASK, tuning.uhf ? BK_ROUTE_UHF_TX : BK_ROUTE_VHF_TX);
    /* Ultra low keeps the calibrated low-power bias and reduces both BK4819 gain stages.
     * The drive was set before opening the RF path. Antenna power is board-dependent. */
    board_bk_write(BK_REG_PA, (uint16_t)(pa_drive(settings->power) | BK_PA_ENABLE |
                                         (uint16_t)tuning.pa << BK_PA_BIAS_SHIFT));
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
    /* Allow the same warm retune as a channel change before resetting the
     * chip. A reset on every retry can repeat a cold-start readback failure. */
    uint32_t retry_ms = receiver->reset_on_retry ? 250u : 40u;
    bool retry_tune = status->active && !status->valid &&
                      now - status->tuned_at >= pdMS_TO_TICKS(retry_ms);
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
        bool reset = !status->active || (!tune_changed && receiver->reset_on_retry);
        if (reset) {
            receiver_initialize(calibration);
        }
        *status = (FmStatus){.frequency_10hz = settings->frequency_10hz, .active = true};
        status->valid = receiver_tune(settings, calibration, &tuning, status);
        receiver->reset_on_retry = !status->valid && !reset && !tune_changed;
        now = xTaskGetTickCount();
        status->tuned_at = now;
        receiver->settings = *settings;
        receiver->last_sample = now;
        receiver->ptt_latched = ptt || board_ptt_pressed();
    }

    if (ptt && !receiver->ptt_latched) {
        receiver->ptt_latched = true;
        uint16_t detector = board_bk_read(BK_REG_DETECTOR);
        bool carrier = (detector & BK_CARRIER) != 0;
        /* Stock 0x0800988E blocks on carrier in mode 1, 0x0800444A on open RX in mode 2. */
        bool busy = carrier && (settings->tx_admit != 2 || radio_tone_matches(settings->rx_tone, detector));
        if (status->valid && tx_allowed && calibration->from_flash && !settings->scan &&
            (!settings->tx_admit || !busy)) {
            status->transmitting = transmitter_on(calibration, settings, receiver->packet_tx);
            status->audio = false;
            status->rf_carrier = false;
            status->carrier = false;
            receiver->tx_started = xTaskGetTickCount();
            if (status->transmitting) {
                receiver->settings.power = settings->power;
                receiver->settings.tx_10hz = settings->tx_10hz;
                return;
            }
            FmTuning tuning;
            transmitter_off(settings->power);
            status->valid = fm_tuning(calibration, settings, &tuning) &&
                            receiver_tune(settings, calibration, &tuning, status);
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
    status->rssi = board_bk_read(BK_REG_RSSI) & BK_RSSI_MASK;
    uint16_t detector = board_bk_read(BK_REG_DETECTOR);
    status->tone_match = radio_tone_matches(settings->rx_tone, detector);
    status->rf_carrier = (detector & BK_CARRIER) != 0;
    status->carrier = status->rf_carrier && status->tone_match;
    bool audio = monitor || (status->tone_match && (status->carrier || settings->squelch == 0));
    if (audio != status->audio) {
        receiver_audio(calibration, audio);
        status->audio = audio;
    }
}

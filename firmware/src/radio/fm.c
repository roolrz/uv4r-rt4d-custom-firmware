#include "fm.h"

/* Stock 0x08012294 returns these steps in 10 Hz units. */
const uint32_t fm_steps_10hz[FM_STEP_COUNT] = {
    1, 2, 3, 5, 10, 25, 50, 125, 250, 500, 625, 833, 1000, 1250, 2000, 2500,
    5000, 10000, 50000, 100000, 500000
};

static const uint32_t limits[FM_BAND_COUNT][2] = {
    [FM_VHF] = {13600000, 17400000},
    [FM_UHF] = {40000000, 48000000}
};

/* Only the fields consumed by FM RX, from stock 0x08023FDC.
 * The first eight bins cover VHF (135 MHz origin), and all 16 cover UHF. */
const FmCalibration fm_factory_calibration = {
    .header = {[0] = 0x9a, [8] = 6, [9] = 0, [10] = 6, [11] = 4},
    .row = {
        [FM_VHF] = {
            [1] = 0x80,
            [48] = 42,42,42,42,42,42,42,42,40,40,40,40,40,40,40,40,
            [64] = 75,75,75,75,75,75,75,75,80,80,80,80,80,80,80,80,
            [80] = 40,40,40,40,40,40,40,40,35,35,35,35,35,35,35,35,
            [96] = 75,75,75,75,75,75,75,75,75,75,75,75,75,75,75,75
        },
        [FM_UHF] = {
            [0] = 0x32, 0x80,
            [48] = 42,43,43,43,43,43,43,43,43,44,44,44,44,44,44,44,
            [64] = 75,75,75,75,75,75,75,75,75,75,75,75,75,75,75,75,
            [80] = 42,42,42,42,42,42,42,42,42,42,42,42,42,42,42,42,
            [96] = 75,75,75,75,75,75,75,75,75,75,75,75,75,75,75,75
        }
    },
    .mic_gain = 15,
    .af_gain = 55,
    .glitch_level = 6,
};

bool fm_band(uint32_t frequency_10hz, FmBand *band)
{
    for (FmBand i = FM_VHF; i < FM_BAND_COUNT; ++i) {
        if (frequency_10hz >= limits[i][0] && frequency_10hz <= limits[i][1]) {
            *band = i;
            return true;
        }
    }
    return false;
}

uint32_t fm_step_frequency(uint32_t frequency_10hz, uint8_t step, bool up)
{
    FmBand band;
    if (step >= FM_STEP_COUNT || !fm_band(frequency_10hz, &band)) {
        return frequency_10hz;
    }
    uint32_t increment = fm_steps_10hz[step];
    uint32_t next = up ? frequency_10hz + increment : frequency_10hz - increment;
    if (next > limits[band][1]) {
        return limits[band][0];
    }
    if (next < limits[band][0]) {
        return limits[band][1];
    }
    return next;
}

static uint16_t threshold(uint8_t base, uint8_t adjustment)
{
    uint8_t open = (uint8_t)(base + adjustment + 2);
    uint8_t close = (uint8_t)(base + adjustment - 4);
    return (uint16_t)(open << 8) | close;
}

bool fm_tuning(const FmCalibration *calibration, const FmSettings *settings, FmTuning *tuning)
{
    static const uint8_t noise[FM_SQL_MAX + 1] = {10,10,9,8,7,6,5,4,3,2,1};
    static const uint8_t rssi[FM_SQL_MAX + 1] = {0,0,2,4,6,10,16,22,28,34,38};
    FmBand band;
    if (settings->squelch >= sizeof noise || !fm_band(settings->frequency_10hz, &band)) {
        return false;
    }
    /* 0x08010F14 chooses a 5 MHz bin and 0x08004014 applies the offset. */
    uint32_t origin = band == FM_VHF ? 13500000u : 40000000u;
    uint32_t index = (settings->frequency_10hz - origin) / 500000u;
    if (index > 15) {
        index = 15;
    }
    const uint8_t *row = calibration->row[band];
    uint16_t offset = (uint16_t)(row[0] | row[1] << 8);
    tuning->frequency_10hz = settings->frequency_10hz + offset - 0x8000u;
    tuning->noise_threshold = threshold(row[(settings->narrow ? 80 : 48) + index], noise[settings->squelch]);
    tuning->rssi_threshold = threshold(row[(settings->narrow ? 96 : 64) + index], rssi[settings->squelch]);
    tuning->uhf = band == FM_UHF;
    tuning->pa = row[(settings->power == FM_POWER_HIGH ? 16 : 32) + index];
    unsigned deviation = settings->narrow ? 10 : 3;
    tuning->deviation = (uint16_t)(row[deviation] | (uint16_t)row[deviation + 1] << 8);
    return true;
}

bool fm_scan_advance(uint32_t now, uint32_t tuned_at, uint32_t quiet_since, bool carrier)
{
    return !carrier && now - tuned_at >= 180u && now - quiet_since >= FM_SCAN_RESUME_MS;
}

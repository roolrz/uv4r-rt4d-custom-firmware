#ifndef RADIO_FM_H
#define RADIO_FM_H

#include <stdbool.h>
#include <stdint.h>
#include "tone.h"

/* Stock calibration header, followed by one row per band. */
#define FM_CAL_MAGIC                 0x9au
#define FM_CAL_HIGH_PAIR             8u
#define FM_CAL_HIGH_SINGLE           9u
#define FM_CAL_LOW_PAIR              10u
#define FM_CAL_LOW_SINGLE            11u

/* Byte offsets within one band row. Each lookup table has 16 bins. */
#define FM_CAL_DEV_WIDE              3u
#define FM_CAL_DEV_NARROW            10u
#define FM_CAL_PA_HIGH               16u
#define FM_CAL_PA_LOW                32u
#define FM_CAL_NOISE_WIDE            48u
#define FM_CAL_RSSI_WIDE             64u
#define FM_CAL_NOISE_NARROW          80u
#define FM_CAL_RSSI_NARROW           96u

enum {
    FM_CAL_HEADER_SIZE = 32,
    FM_CAL_ROW_SIZE = 112,
    FM_DEFAULT_10HZ = 43850000,
    FM_SQL_MAX = 10,
    FM_SCAN_RESUME_MS = 500
};

typedef enum { FM_VHF, FM_UHF, FM_BAND_COUNT } FmBand;
typedef enum { FM_POWER_LOW, FM_POWER_HIGH, FM_POWER_ULTRA_LOW, FM_POWER_COUNT } FmPower;

typedef struct {
    uint8_t header[FM_CAL_HEADER_SIZE];
    uint8_t row[FM_BAND_COUNT][FM_CAL_ROW_SIZE];
    bool from_flash;
    uint8_t mic_gain;
    uint8_t af_gain;
    uint8_t glitch_level;
} FmCalibration;

typedef struct {
    uint32_t frequency_10hz;
    uint16_t noise_threshold;
    uint16_t rssi_threshold;
    bool uhf;
    uint8_t pa;
    uint16_t deviation;
} FmTuning;

typedef struct {
    uint32_t frequency_10hz;
    uint32_t tx_10hz;
    uint32_t tx_limit_ms;
    uint8_t step;
    uint8_t squelch;
    bool narrow;
    bool scan;
    FmPower power;
    bool receive_only;
    uint8_t tx_admit;
    RadioTone rx_tone;
    RadioTone tx_tone;
} FmSettings;

enum { FM_STEP_COUNT = 21, FM_DEFAULT_STEP = 5 };
extern const uint32_t fm_steps_10hz[FM_STEP_COUNT];
extern const FmCalibration fm_factory_calibration;

bool fm_band(uint32_t frequency_10hz, FmBand *band);
uint32_t fm_step_frequency(uint32_t frequency_10hz, uint8_t step, bool up);
bool fm_tuning(const FmCalibration *calibration, const FmSettings *settings, FmTuning *tuning);
bool fm_scan_advance(uint32_t now, uint32_t tuned_at, uint32_t quiet_since, bool carrier);

#endif

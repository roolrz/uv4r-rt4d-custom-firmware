#ifndef RADIO_FM_RX_H
#define RADIO_FM_RX_H

#include "fm.h"

typedef struct {
    uint32_t frequency_10hz;
    uint32_t tuned_at;
    uint16_t rssi;
    bool active;
    bool valid;
    bool rf_carrier;
    bool carrier;
    bool audio;
    bool transmitting;
    bool tx_blocked;
    bool tone_match;
} FmStatus;

typedef struct {
    FmStatus status;
    FmSettings settings;
    uint32_t last_sample;
    uint32_t tx_started;
    bool ptt_latched;
} FmReceiver;

void fm_rx_update(FmReceiver *receiver, const FmCalibration *calibration,
                  const FmSettings *settings, bool enabled, bool monitor, bool ptt, bool tx_allowed);

#endif

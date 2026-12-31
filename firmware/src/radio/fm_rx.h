#ifndef RADIO_FM_RX_H
#define RADIO_FM_RX_H

#include "fm.h"

typedef struct {
    uint32_t frequency_10hz;
    uint32_t tuned_at;
    uint32_t expected_10hz;
    uint32_t readback_10hz;
    uint16_t rssi;
    bool active;
    bool valid;
    bool hf_aprs;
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
    bool packet_tx;
    bool ptt_latched;
    bool reset_on_retry;
} FmReceiver;

void fm_rx_update(FmReceiver *receiver, const FmCalibration *calibration,
                  const FmSettings *settings, bool enabled, bool monitor, bool ptt, bool tx_allowed);

#endif

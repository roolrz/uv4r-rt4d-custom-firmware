#ifndef PACKET_RADIO_H
#define PACKET_RADIO_H

#include "packet.h"
#include "fm_rx.h"

/* Called only by task_radio. Reports are copied to the UI under its snapshot lock. */
void packet_radio_update(FmReceiver *rx, const FmCalibration *cal, const FmSettings *settings,
                         bool enabled, bool monitor, bool ptt, bool allowed,
                         const PacketConfig *config, uint32_t now);
bool packet_hf_frame(const uint8_t *frame, size_t length);
const PacketReport *packet_last(void);
const PacketStats *packet_stats(void);
#endif

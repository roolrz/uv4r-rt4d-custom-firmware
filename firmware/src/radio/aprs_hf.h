#ifndef RADIO_APRS_HF_H
#define RADIO_APRS_HF_H

#include "dmr.h"
#include "packet_radio.h"

/* Only task_radio owns this state. No BK4819 or analog audio access. */
bool aprs_hf_native(const Hf6853 *hf);
void aprs_hf_reply(const uint8_t *frame, size_t size, uint32_t now);
void aprs_hf_stop(Hf6853 *hf, uint32_t now);
FmStatus aprs_hf_tick(Hf6853 *hf, DmrRadio *radio, const FmSettings *fm,
                      const PacketConfig *cfg, bool permitted, bool ptt, bool pressed, uint32_t now);
void aprs_hf_stats(PacketStats *stats);
#endif

#ifndef RADIO_CODEPLUG_H
#define RADIO_CODEPLUG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "tone.h"

enum {
    STOCK_RECORD_SIZE = 48,
    STOCK_CHANNEL_COUNT = 1024,
    STOCK_CHANNEL_BASE = 0x4000,
    STOCK_VFO_BASE = 0x1c000,
    STOCK_STATE_BASE = STOCK_VFO_BASE + 2 * STOCK_RECORD_SIZE,
    STOCK_STATE_SIZE = 47,
    STOCK_ZONE_BASE = 0x1e000,
    STOCK_ZONE_COUNT = 250,
    STOCK_ZONE_MEMBERS = 250,
    STOCK_ZONE_SIZE = 20 + 2 * STOCK_ZONE_MEMBERS
};

typedef enum { STOCK_DMR, STOCK_ANALOG } StockMode;

typedef struct {
    uint32_t rx_10hz;
    uint32_t tx_10hz;
    uint32_t tx_limit_ms;
    StockMode mode;
    uint8_t modulation;
    uint8_t signaling;
    uint8_t power;
    uint8_t tx_admit;
    uint8_t color_code;
    uint8_t time_slot;
    uint16_t contact;
    uint16_t rx_group;
    uint16_t encryption;
    uint8_t options;
    uint32_t channel_id;
    bool receive_only;
    bool transmit_only;
    bool narrow;
    bool skip_scan;
    RadioTone rx_tone;
    RadioTone tx_tone;
} StockChannel;

typedef struct {
    uint16_t last[2];
    uint16_t members[STOCK_ZONE_MEMBERS];
    unsigned count;
    char name[17];
} StockZone;

bool stock_channel_decode(StockChannel *channel, const uint8_t record[STOCK_RECORD_SIZE]);
void stock_fm_encode(uint8_t record[STOCK_RECORD_SIZE], const StockChannel *channel);
bool stock_save_new_channel(unsigned slot, const uint8_t record[STOCK_RECORD_SIZE],
                            bool (*read)(uint32_t, uint8_t *, size_t),
                            bool (*program)(uint32_t, const uint8_t *, size_t));
bool stock_zone_decode(StockZone *zone, const uint8_t record[STOCK_ZONE_SIZE]);
uint16_t stock_le16(const uint8_t *bytes);
uint32_t stock_le32(const uint8_t *bytes);
bool stock_tx_frequency_allowed(const uint8_t *settings, uint32_t frequency_10hz);
uint32_t stock_timeout_ms(uint8_t setting);

#endif

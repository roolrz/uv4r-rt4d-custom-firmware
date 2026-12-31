#ifndef RADIO_CODEPLUG_H
#define RADIO_CODEPLUG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "tone.h"

/* External NOR byte addresses and record strides. */
#define STOCK_CONTACT_BASE  0x05e000u
#define STOCK_CONTACT_SIZE  21u
#define STOCK_RX_GROUP_BASE 0x0c6000u
#define STOCK_RX_GROUP_SIZE 80u
#define STOCK_CALL_LOG_BASE 0x126000u
#define STOCK_CALL_LOG_SIZE 32u

/* Offsets relative to the stock settings block. */
#define STOCK_AUTOLOCK               0x5fu
#define STOCK_LIGHT_ENABLED          0x60u
#define STOCK_BRIGHTNESS             0x61u
#define STOCK_LIGHT_TIME             0x62u
#define STOCK_CONTRAST               0xe9u
#define STOCK_SQUELCH                0x102u
#define STOCK_MIC_GAIN               0x105u
#define STOCK_AF_GAIN                0x106u
#define STOCK_GLITCH_LEVEL           0x114u
#define STOCK_DMR_RADIO_ID       0x180u
#define STOCK_DMR_MIC_0          0x185u
#define STOCK_DMR_MIC_1          0x186u
#define STOCK_DMR_RX_LEVEL       0x187u
#define STOCK_DMR_TX_LEVEL       0x188u
#define STOCK_DMR_SETTING_4D     0x193u
#define STOCK_DMR_SETTING_55     0x196u
#define STOCK_DMR_SETTING_5D     0x195u
#define STOCK_DMR_SETTING_0C     0x63u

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

/* All continuous digital modes use record class 2. Only the decoded
 * mode is extended. Existing FM/DMR/YSF bytes remain unchanged. */
typedef enum {
    STOCK_DMR, STOCK_ANALOG, STOCK_YSF, STOCK_NXDN, STOCK_P25, STOCK_DSTAR, STOCK_M17
} StockMode;

typedef struct {
    uint16_t access; /* RAN, NAC or CAN */
    union {
        struct { uint32_t source; uint16_t target; bool individual; };
        struct { char my[10], ur[10]; };
    };
} DvSettings;

enum { YSF_CALL_LENGTH = 10, YSF_DG_MAX = 99 };
typedef struct {
    char call[YSF_CALL_LENGTH + 1];
    uint8_t rx_dg, tx_dg;
} YsfSettings;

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
    union { YsfSettings ysf; DvSettings dv; };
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

#ifndef POWER_STORE_H
#define POWER_STORE_H
#include "fm.h"
#include "codeplug.h"

/* UV4P v1. One nibble per channel, then 4-byte edits that never cross a NOR page. */
enum {
    POWER_ADDRESS = 0x2800, POWER_SIZE = 0x2ef8 - POWER_ADDRESS,
    POWER_MAP_BYTES = STOCK_CHANNEL_COUNT / 2, POWER_LOG = 6 + POWER_MAP_BYTES + 2,
    POWER_FOLLOW = FM_POWER_COUNT + 1, POWER_USER_ONLY = STOCK_CHANNEL_COUNT
};
typedef struct {
    uint8_t map[POWER_MAP_BYTES];
    FmPower user;
    unsigned next;
} PowerStore;

bool power_decode(PowerStore *store, const uint8_t data[POWER_SIZE]);
unsigned power_choice(const PowerStore *store, unsigned slot);
void power_set(PowerStore *store, unsigned slot, bool follow, FmPower level);
void power_entry(uint8_t out[4], unsigned slot, bool follow, FmPower level);
#endif

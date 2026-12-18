#include "power_store.h"
#include "crc16.h"
#include <string.h>

enum { LOG_TAG = 0xa000, LOG_USER = 0xc000, LOG_FOLLOW = 0x1000, LOG_LEVEL_SHIFT = 10, SLOT_MASK = 1023 };
_Static_assert(STOCK_CHANNEL_COUNT == SLOT_MASK + 1, "UV4P slot count");

unsigned power_choice(const PowerStore *store, unsigned slot)
{
    return (store->map[slot / 2] >> (4 * (slot % 2))) & 15u;
}

void power_set(PowerStore *store, unsigned slot, bool follow, FmPower level)
{
    unsigned shift = 4 * (slot % 2);
    unsigned choice = follow ? POWER_FOLLOW : 1u + level;
    uint8_t *pair = &store->map[slot / 2];
    *pair = (*pair & ~(15u << shift)) | (choice << shift);
    if (follow) store->user = level;
}

void power_entry(uint8_t out[4], unsigned slot, bool follow, FmPower level)
{
    unsigned word = slot == POWER_USER_ONLY ? LOG_USER | level :
                    LOG_TAG | (follow ? LOG_FOLLOW : 0) | (level << LOG_LEVEL_SHIFT) | slot;
    out[0] = word;
    out[1] = word >> 8;
    unsigned crc = packet_crc(out, 2, 0xffff);
    out[2] = crc;
    out[3] = crc >> 8;
}

static bool erased(const uint8_t *bytes, unsigned count)
{
    while (count--) if (*bytes++ != 0xff) return false;
    return true;
}

bool power_decode(PowerStore *store, const uint8_t data[POWER_SIZE])
{
    *store = (PowerStore){.next = POWER_LOG};
    if (!erased(data, POWER_LOG)) {
        if (memcmp(data, "UV4P", 4) || data[4] != 1 || data[5] >= FM_POWER_COUNT ||
            packet_crc(data, POWER_LOG-2, 0xffff) != stock_le16(data+POWER_LOG-2)) goto invalid;
        store->user = data[5];
        memcpy(store->map, data+6, POWER_MAP_BYTES);
        for (unsigned i=0; i<STOCK_CHANNEL_COUNT; ++i)
            if (power_choice(store, i) > POWER_FOLLOW) goto invalid;
    }
    while (store->next < POWER_SIZE) {
        const uint8_t *entry = data + store->next;
        if (erased(entry, 4)) {
            if (!erased(entry, POWER_SIZE - store->next)) goto invalid;
            break;
        }
        unsigned word = stock_le16(entry);
        unsigned level = (word >> LOG_LEVEL_SHIFT) & 3u;
        if (packet_crc(entry, 2, 0xffff) != stock_le16(entry+2)) goto invalid;
        if (word >= LOG_USER && word < LOG_USER + FM_POWER_COUNT)
            store->user = (FmPower)(word - LOG_USER);
        else if ((word & 0xe000) == LOG_TAG && level < FM_POWER_COUNT)
            power_set(store, word & SLOT_MASK, word & LOG_FOLLOW, (FmPower)level);
        else goto invalid;
        store->next += 4;
    }
    return true;
invalid:
    *store = (PowerStore){.next = POWER_SIZE};
    return false;
}

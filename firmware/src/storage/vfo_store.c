#include "vfo_store.h"

#include <string.h>

bool vfo_store_save(VfoStore *store, const uint8_t records[2][STOCK_RECORD_SIZE],
                    const uint8_t state[STOCK_STATE_SIZE])
{
    enum { VFO_BYTES = 2 * STOCK_RECORD_SIZE };
    if (!store->sector) {
        return false;
    }
    if (!store->pending) {
        if (!store->read(STOCK_VFO_BASE, store->sector, VFO_NOR_SECTOR)) {
            return false;
        }
        if (memcmp(store->sector, records, VFO_BYTES) == 0 &&
            memcmp(store->sector + VFO_BYTES, state, STOCK_STATE_SIZE) == 0) {
            return true;
        }
    }

    memcpy(store->sector, records, VFO_BYTES);
    memcpy(store->sector + VFO_BYTES, state, STOCK_STATE_SIZE);
    /* Retain the complete sector until every page verifies, including on retry. */
    store->pending = true;
    if (!store->erase(STOCK_VFO_BASE)) {
        return false;
    }
    for (unsigned offset = 0; offset < VFO_NOR_SECTOR; offset += VFO_NOR_PAGE) {
        uint8_t verify[VFO_NOR_PAGE];
        uint32_t address = STOCK_VFO_BASE + offset;
        const uint8_t *page = store->sector + offset;
        if (!store->program(address, page, sizeof verify) ||
            !store->read(address, verify, sizeof verify) || memcmp(verify, page, sizeof verify) != 0) {
            return false;
        }
    }
    store->pending = false;
    return true;
}

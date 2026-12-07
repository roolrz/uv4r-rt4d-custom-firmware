#ifndef RADIO_VFO_STORE_H
#define RADIO_VFO_STORE_H

#include "codeplug.h"
#include <stddef.h>

enum { VFO_NOR_SECTOR = 4096, VFO_NOR_PAGE = 256 };

typedef struct {
    bool (*read)(uint32_t address, uint8_t *out, size_t size);
    bool (*program)(uint32_t address, const uint8_t *data, size_t size);
    bool (*erase)(uint32_t address);
    uint8_t sector[VFO_NOR_SECTOR];
    bool pending;
} VfoStore;

bool vfo_store_save(VfoStore *store, const uint8_t records[2][STOCK_RECORD_SIZE],
                    const uint8_t state[STOCK_STATE_SIZE]);

#endif

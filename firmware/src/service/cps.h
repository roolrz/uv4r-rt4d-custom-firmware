#ifndef RADIO_CPS_H
#define RADIO_CPS_H

#include "spi_nor.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { CPS_BLOCK_SIZE = 1024, CPS_BLOCK_FRAME = CPS_BLOCK_SIZE + 4, CPS_SECTOR_SIZE = NOR_SECTOR_SIZE };

typedef struct {
    bool (*read_flash)(uint32_t address, uint8_t *data, size_t size);
    bool (*reply)(const uint8_t *data, size_t size);
    bool (*write_sector)(uint32_t address, const uint8_t data[CPS_SECTOR_SIZE]);
} CpsIo;

typedef struct {
    uint8_t bytes[CPS_BLOCK_FRAME];
    uint32_t last_byte_ms;
    uint16_t used;
    uint16_t expected;
    bool connected;
    bool web_session;
    bool crc_pending;
    uint16_t sector_crc;
    uint32_t received, overrun, line_errors, full, peak;
    uint32_t copy_overlaps, copy_peak, partial_frames, tx_failures;
    uint32_t blocks_read;
    uint32_t sectors_written;
    uint32_t errors;
    uint8_t write_command;
    uint16_t write_next;
    uint8_t sector[CPS_SECTOR_SIZE];
} Cps;

bool cps_writable_sector(uint32_t address);
void cps_receive(Cps *cps, CpsIo io, uint8_t byte, uint32_t now_ms);

#endif

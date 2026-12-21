#ifndef RADIO_RESUME_H
#define RADIO_RESUME_H
#include "codeplug.h"
#include "spi_nor.h"

/* Two empty sectors in the stock image, between call logs and SMS conversion. */
enum { RESUME_BASE = 0x14a000, RESUME_END = RESUME_BASE + 2 * NOR_SECTOR_SIZE,
       RESUME_BYTES = 16, ALL_CHANNELS = 0xff, RESUME_LANG_MAX = 2 };
typedef struct {
    uint16_t slot[2]; /* zero based, UINT16_MAX if VFO has no cached channel */
    uint8_t zone[2];
    bool vfo[2];
    uint8_t active;
    uint8_t lang; /* 0 = Auto, 1 = zh, 2 = en */
} Selection;

typedef struct {
    bool (*read)(uint32_t address, uint8_t *out, size_t size);
    bool (*program)(uint32_t address, const uint8_t *data, size_t size);
    bool (*erase)(uint32_t address);
} ResumeIo;

typedef struct {
    ResumeIo io;
    Selection saved;
    uint32_t sequence;
    unsigned bank, used[2];
    bool valid, writable;
} ResumeLog;

bool resume_open(ResumeLog *log, ResumeIo io);
bool resume_save(ResumeLog *log, const Selection *state);
bool selection_equal(const Selection *a, const Selection *b);
#endif

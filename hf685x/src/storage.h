#ifndef FM100_STORAGE_H
#define FM100_STORAGE_H
#include <stdint.h>
typedef uint32_t (*ReadWord)(void);
typedef void (*SelectLine)(uint32_t);
typedef struct {
    ReadWord status, data;
    SelectLine select;
} FlashReader;
void read_physical(FlashReader *, uint8_t *, uint32_t, unsigned);
unsigned read_records(FlashReader *, int32_t, uint8_t *, unsigned);
#endif

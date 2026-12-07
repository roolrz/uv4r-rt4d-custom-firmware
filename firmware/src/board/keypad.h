#ifndef RADIO_KEYPAD_H
#define RADIO_KEYPAD_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t (*read_rows)(void);
    void (*drive_column)(unsigned column, bool released);
    void (*delay_us)(uint32_t us);
} KeypadIo;

/* Bits 0..3 of read_rows are active low contacts, represented as set bits. */
uint32_t keypad_scan(KeypadIo io);

#endif

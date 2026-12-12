#ifndef FM100_RECEIVE_H
#define FM100_RECEIVE_H

#include <stdbool.h>
#include <stdint.h>

enum { BLOCK = 240, RING = 2160, SYNC_SAMPLES = 180 };

typedef struct {
    int16_t *first;
    int16_t *second;
    int16_t *ring;
    unsigned write;
} RxState;

uint16_t frame_checksum(const uint8_t *data, uint16_t size);
void filter_block(RxState *state, const int16_t input[BLOCK], unsigned mode, bool invert,
                  const int16_t taps17[17], const int16_t taps65[65]);
int detect_sync(const int16_t samples[SYNC_SAMPLES], unsigned mode, int16_t *polarity);
#endif

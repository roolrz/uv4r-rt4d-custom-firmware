#ifndef FM100_M17_RX_H
#define FM100_M17_RX_H
#include <stdint.h>
#include <stddef.h>

enum { M17_LSF=0x55f7, M17_STREAM=0xff5d, M17_PAYLOAD=46 };
typedef struct {
    int16_t raw[41], filtered[40];
    unsigned head, phase, peak, age, wait, symbols;
    int32_t level;
    int16_t center;
    int inverted;
    uint16_t sync;
    uint8_t payload[M17_PAYLOAD];
} M17Rx;
/* The callback receives 184 hard decisions packed MSB first, before FEC.
 * Copy the buffer before returning. Zero-initialize before each capture. */
typedef void (*M17Frame)(uint16_t sync,const uint8_t *payload);
void m17_feed(M17Rx *,const int16_t *,size_t,M17Frame);
#endif

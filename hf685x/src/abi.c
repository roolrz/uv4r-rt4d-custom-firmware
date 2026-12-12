/* QEMU-only binding of the C model to the FM100B 1.2.0.32 memory map. */
#include "rx_map.h"
#include "receive.h"

void rx_filter(const int16_t input[BLOCK])
{
    uint16_t *cursor = (uint16_t *)RX_WRITE_CURSOR;
    RxState state = {
        .first = (int16_t *)RX_FIR17_STATE,
        .second = (int16_t *)RX_FIR65_STATE,
        .ring = (int16_t *)RX_FILTER_RING,
        .write = *cursor
    };
    filter_block(&state, input, *(const uint8_t *)RX_FILTER_MODE,
                 *(const uint8_t *)RX_FILTER_INVERT == 1,
                 (const int16_t *)RX_FIR17_TAPS, (const int16_t *)RX_FIR65_TAPS);
    *cursor = state.write;
}

#include "packet.h"
#include <string.h>

static uint8_t parity(uint8_t history)
{
    return (history ^ (history >> 2) ^ (history >> 5) ^ (history >> 6)) & 1;
}

/* Seven columns of 16 bits. Data and convolutional check bits are
 * serialized LSB first before the transpose. */
static unsigned column(unsigned i)
{
    return (i % 7) * 16 + i / 7;
}

void mdc_encode(uint8_t out[MDC_BYTES], uint16_t id)
{
    const uint8_t sync[] = {0,0,0,0x07,0x09,0x2a,0x44,0x6f};
    uint8_t msg[7] = {1, 0x80, id >> 8, id};
    uint16_t crc = packet_crc(msg, 4, 0);
    msg[4] = crc;
    msg[5] = crc >> 8;
    memcpy(out, sync, sizeof sync);
    memset(out + sizeof sync, 0, MDC_DATA);
    uint8_t history = 0;
    for (unsigned i = 0; i < 56; ++i) {
        unsigned bit = (msg[i/8] >> (i%8)) & 1;
        history = (history << 1) | bit;
        unsigned a = column(i), b = column(i+56);
        out[8+a/8] |= bit << (7-a%8);
        out[8+b/8] |= parity(history) << (7-b%8);
    }
    unsigned last = 0;
    for (unsigned i = 0; i < MDC_BYTES; ++i) {
        unsigned raw = out[i];
        out[i] = ~(raw ^ (raw >> 1) ^ (last << 7));
        last = raw & 1;
    }
}

static bool decode(const uint8_t *data, bool invert, int flip, uint16_t *id)
{
    uint8_t msg[14] = {0};
    unsigned last = 1; /* final sync bit */
    for (unsigned i = 0; i < 112; ++i) {
        last ^= ((data[i/8] >> (7-i%8)) & 1) ^ !invert ^ ((int)i == flip);
        unsigned j = (i%16)*7 + i/16;
        msg[j/8] |= last << (j%8);
    }
    if (msg[0] != 1 || packet_crc(msg,4,0) != (msg[4] | msg[5]<<8))
        return false;
    unsigned errors = 0;
    uint8_t history = 0;
    for (unsigned i = 0; i < 56; ++i) {
        history = (history << 1) | ((msg[i/8] >> (i%8)) & 1);
        errors += parity(history) ^ ((msg[7+i/8] >> (i%8)) & 1);
    }
    if (errors > 3) return false;
    *id = (msg[2]<<8) | msg[3];
    return true;
}

bool mdc_decode(const uint8_t data[MDC_DATA], uint16_t *id)
{
    /* Try a single bad tone decision before differential decoding. A single
     * decision error otherwise propagates through the rest of the block. */
    for (int flip = -1; flip < 112; ++flip)
        if (decode(data,false,flip,id) || decode(data,true,flip,id)) return true;
    return false;
}

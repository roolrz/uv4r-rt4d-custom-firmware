#ifndef RADIO_CRC16_H
#define RADIO_CRC16_H
#include <stdint.h>

/* Reflected 0x1021 with complemented output. MDC starts at zero,
 * AX.25 and the CPS settings extension start at 0xffff. */
static inline uint16_t packet_crc(const uint8_t *data, unsigned length, uint16_t crc)
{
    while (length--) {
        crc ^= *data++;
        for (unsigned i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ ((crc & 1) ? 0x8408u : 0);
    }
    return (uint16_t)~crc;
}

#endif

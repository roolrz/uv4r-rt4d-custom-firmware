#ifndef RADIO_PACKET_H
#define RADIO_PACKET_H

#include "crc16.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

enum { MDC_BYTES = 22, MDC_DATA = 14, APRS_TEXT = 67, PACKET_BYTES = 192 };
typedef enum { PACKET_OFF, MDC_ID, APRS_POSITION, APRS_MESSAGE, APRS_LISTEN } PacketMode;
typedef struct {
    PacketMode mode;
    uint16_t id;
    char call[10], target[10], position[20], text[APRS_TEXT+1], via[2][10];
} PacketConfig;

typedef struct {
    uint32_t serial;
    PacketMode kind;
    uint16_t id;
    char from[10], to[10], text[APRS_TEXT+7];
} PacketReport;

typedef struct {
    uint32_t syncs;
    uint32_t words;
    uint32_t decoded, hf_decoded, hf_ready, hf_fallback;
    bool hf_listening;
} PacketStats;

/* Tone decisions in chronological order, MSB first within each byte. */
typedef struct {
    uint8_t bytes[PACKET_BYTES];
    unsigned bits;
} PacketBits;

typedef struct {
    uint8_t frame[256];
    unsigned bits, ones;
    bool previous, synced;
} AprsDecoder;

void mdc_encode(uint8_t out[MDC_BYTES], uint16_t id);
bool mdc_decode(const uint8_t data[MDC_DATA], uint16_t *id);
bool aprs_call(const char *call);
bool aprs_position(const char *position);
bool aprs_message(const char *text);
enum { APRS_UI_MAX = 16 + 14 + 11 + APRS_TEXT };
size_t aprs_ui(const PacketConfig *config, uint8_t frame[APRS_UI_MAX]);
bool aprs_encode(const PacketConfig *config, PacketBits *out);
bool aprs_parse_frame(const uint8_t *frame, unsigned bytes, PacketReport *out);
bool aprs_receive(AprsDecoder *rx, bool tone, PacketReport *report);


#endif

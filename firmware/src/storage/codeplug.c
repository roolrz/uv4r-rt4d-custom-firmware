#include "spi_nor.h"
#include "codeplug.h"
#include "crc16.h"

#include <string.h>

uint32_t stock_le32(const uint8_t *bytes)
{
    return bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

static bool stock_frequency_valid(uint32_t value)
{
    return (value >= 1800000u && value <= 62000000u) ||
           (value >= 84000000u && value <= 100000000u);
}

uint16_t stock_le16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | (uint16_t)bytes[1] << 8);
}

static void store_le(uint8_t *bytes, uint32_t value, unsigned size)
{
    for (unsigned i = 0; i < size; ++i) {
        bytes[i] = (uint8_t)value;
        value >>= 8;
    }
}

static void encode_tone(uint8_t *bytes, RadioTone tone)
{
    store_le(bytes, ((uint32_t)tone.kind << 12) | tone.value, 2);
}

void stock_fm_encode(uint8_t record[STOCK_RECORD_SIZE], const StockChannel *channel)
{
    unsigned timeout = channel->tx_limit_ms <= 15000u ? channel->tx_limit_ms / 5000u :
                                                        (channel->tx_limit_ms / 15000u) + 2u;
    record[0] = (record[0] & 0x0fu) | 0x40u | (channel->receive_only ? 0x10u : 0u);
    record[2] = (uint8_t)((timeout & 0x3fu) | (channel->power ? 0x40u : 0u));
    record[3] = (uint8_t)((record[3] & ~0x18u) | (channel->tx_admit & 3u) << 3);
    record[4] = (uint8_t)((record[4] & 0x0fu) | (channel->narrow ? 0x40u : 0u));
    store_le(record + 5, channel->rx_10hz, 4);
    store_le(record + 9, channel->tx_10hz, 4);
    encode_tone(record + 13, channel->rx_tone);
    encode_tone(record + 15, channel->tx_tone);
}

static RadioTone decode_tone(const uint8_t *bytes, bool alternate_word)
{
    uint16_t bits = stock_le16(bytes);
    return (RadioTone){.value = bits & 0xfffu, .kind = (ToneKind)(bits >> 12),
                       .alternate_word = alternate_word};
}

uint32_t stock_timeout_ms(uint8_t setting)
{
    /* Stock 0x08012368 converts TX, backlight and other timeout settings to seconds. */
    return 1000u * (setting <= 3 ? 5u * setting : 15u * (setting - 2u));
}

/* Custom mode 2 has no stock contact, tone or slot fields. Reject unknown
 * revisions, cross-band splits and partial writes before the channel is indexed. */
static bool dv_call(char *out, const uint8_t *p, unsigned width, bool m17, bool destination)
{
    if (destination && m17 && !memcmp(p, "@ALL     ", 9)) {
        memcpy(out, "@ALL", 5);
        return true;
    }
    for (unsigned i = 0; i < width; i++) {
        unsigned c = p[i];
        if (c == ' ') continue;
        if ((i && !out[i - 1]) || !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' ||
                                    (m17 && (c == '-' || c == '.'))))
            return false;
        out[i] = (char)c;
    }
    return out[0] != 0;
}

/* Versioned mode tags. M17 needs both nine-character calls, so UR[8]
 * occupies byte 4. The lower four bits of byte 3 carry CAN. */
static bool dv_decode(StockChannel *channel, const uint8_t *r, uint32_t rx, uint32_t tx)
{
    enum { NXDN_V1 = 0xd1, P25_V1, DSTAR_V1, M17_V1 };
    if (r[1] < NXDN_V1 || r[1] > M17_V1 || (r[0] & 0x2f) || (r[3] & 0x70) ||
        (r[1] != M17_V1 && (r[4] || (r[3] & 15))))
        return false;
    static const StockMode modes[] = {STOCK_NXDN, STOCK_P25, STOCK_DSTAR, STOCK_M17};
    StockMode mode = modes[r[1] - NXDN_V1];
    *channel = (StockChannel){.mode = mode,
                              .rx_10hz = rx,
                              .tx_10hz = tx,
                              .tx_limit_ms = stock_timeout_ms(r[2] & 63),
                              .power = (r[2] >> 6) == 1,
                              .skip_scan = (r[3] & 128) != 0,
                              .receive_only = (r[0] & 16) != 0};
    DvSettings *dv = &channel->dv;
    memset(dv, 0, sizeof *dv);
    if (mode == STOCK_NXDN || mode == STOCK_P25) {
        dv->access = stock_le16(r + 13);
        dv->source = stock_le32(r + 15);
        dv->target = stock_le16(r + 19);
        dv->individual = r[21] != 0;
        for (unsigned i = 22; i < 30; ++i)
            if (r[i]) return false;
        return dv->target && dv->source &&
               (mode == STOCK_NXDN ? dv->access <= 63 && dv->source <= 65535 && r[21] <= 1
                                   : dv->access <= 4095 && dv->source <= 0xffffff && !r[21]);
    }
    bool m17 = mode == STOCK_M17;
    if (!m17 && r[29]) return false;
    uint8_t ur[9];
    memcpy(ur, r + (m17 ? 22 : 21), 8);
    ur[8] = r[4];
    dv->access = r[3] & 15;
    return dv_call(dv->my, r + 13, m17 ? 9 : 8, m17, false) && dv_call(dv->ur, ur, m17 ? 9 : 8, m17, true);
}

static bool ysf_decode(StockChannel *channel, const uint8_t *record, uint32_t rx, uint32_t tx)
{
    static const uint8_t tag[] = {'Y', 'S', 'F', 1};
    if ((record[0] & 0x2fu) || record[1] || (record[3] & 127u) || record[4] || record[29] ||
        memcmp(record + 13, tag, sizeof tag) ||
        record[17] > YSF_DG_MAX || record[18] > YSF_DG_MAX) return false;

    YsfSettings ysf = {.rx_dg = record[17], .tx_dg = record[18]};
    for (unsigned i = 0; i < YSF_CALL_LENGTH; ++i) {
        char c = (char)record[19 + i];
        if (c == ' ') continue;
        if ((i && !ysf.call[i - 1]) ||
            !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '-')) return false;
        ysf.call[i] = c;
    }
    bool listen = (record[0] & 16u) != 0;
    if (!listen && !ysf.call[0]) return false;
    *channel = (StockChannel){
        .mode = STOCK_YSF, .ysf = ysf, .rx_10hz = rx, .tx_10hz = tx,
        .tx_limit_ms = stock_timeout_ms(record[2] & 0x3fu),
        .power = (record[2] >> 6) == 1, .skip_scan = (record[3] & 128u) != 0,
        .receive_only = listen
    };
    return true;
}

bool stock_channel_decode(StockChannel *channel, const uint8_t record[STOCK_RECORD_SIZE])
{
    /* Stock 0x08010A50 and 0x080123E8 use the same packed format. */
    uint8_t mode = record[0] >> 6;
    uint32_t rx = stock_le32(record + 5);
    uint32_t tx = stock_le32(record + 9);
    if (mode == STOCK_YSF) {
        if (stock_le16(record + 30) != packet_crc(record, 30, 0xffffu) ||
            !((rx >= 13600000u && rx <= 17400000u && tx >= 13600000u && tx <= 17400000u) ||
              (rx >= 40000000u && rx <= 48000000u && tx >= 40000000u && tx <= 48000000u))) return false;
        return record[1] ? dv_decode(channel, record, rx, tx) : ysf_decode(channel, record, rx, tx);
    }
    if (mode > STOCK_ANALOG || !stock_frequency_valid(rx) || !stock_frequency_valid(tx)) {
        return false;
    }
    uint8_t signaling = (record[4] >> 1) & 7u;
    *channel = (StockChannel){
        .rx_10hz = rx,
        .tx_10hz = tx,
        .tx_limit_ms = stock_timeout_ms(record[2] & 0x3fu),
        .mode = (StockMode)mode,
        .modulation = (record[4] >> 4) & 3u,
        .signaling = signaling,
        .power = (record[2] >> 6) == 1,
        .tx_admit = (record[3] >> (mode == STOCK_DMR ? 5 : 3)) & 3u,
        .color_code = record[1] >> 4,
        .time_slot = 1u + ((record[0] >> 1) & 1u),
        .contact = stock_le16(record + 17),
        .rx_group = record[19],
        .encryption = stock_le16(record + 20),
        .options = record[0] & 0x0fu,
        .channel_id = stock_le32(record + 22),
        .receive_only = ((record[0] >> 4) & 3u) == 1,
        .transmit_only = ((record[0] >> 4) & 3u) == 2,
        .narrow = (record[4] >> 6) == 1,
        .skip_scan = (record[3] & 0x80u) != 0,
        .rx_tone = decode_tone(record + 13, signaling == 1 || signaling == 3),
        .tx_tone = decode_tone(record + 15, signaling == 1 || signaling == 3),
    };
    return true;
}

bool stock_zone_decode(StockZone *zone, const uint8_t record[STOCK_ZONE_SIZE])
{
    zone->last[0] = stock_le16(record);
    zone->last[1] = stock_le16(record + 2);
    zone->count = 0;
    unsigned length = 0;
    while (length < 16 && record[4u + length] && record[4u + length] != 0xffu) {
        zone->name[length] = (char)record[4u + length];
        ++length;
    }
    zone->name[length] = '\0';
    for (unsigned i = 0; i < STOCK_ZONE_MEMBERS; ++i) {
        uint16_t slot = stock_le16(record + 20u + 2u * i);
        if (slot < STOCK_CHANNEL_COUNT) {
            zone->members[zone->count++] = slot;
        }
    }
    return zone->count != 0;
}

bool stock_save_new_channel(unsigned slot, const uint8_t record[STOCK_RECORD_SIZE],
                            bool (*read)(uint32_t, uint8_t *, size_t),
                            bool (*program)(uint32_t, const uint8_t *, size_t))
{
    if (slot >= STOCK_CHANNEL_COUNT || (record[0] >> 6) > STOCK_ANALOG) {
        return false;
    }
    uint32_t address = STOCK_CHANNEL_BASE + slot * STOCK_RECORD_SIZE;
    uint8_t existing[STOCK_RECORD_SIZE];
    if (!read(address, existing, sizeof existing)) {
        return false;
    }
    if (memcmp(existing, record, sizeof existing) == 0) {
        return true;
    }
    if (existing[0] != 0xffu) {
        return false;
    }
    for (unsigned i = 1; i < STOCK_RECORD_SIZE; ++i) {
        if (existing[i] != 0xffu && existing[i] != record[i]) {
            return false;
        }
    }

    /* Write the mode byte last so an interrupted save cannot expose a valid channel. */
    unsigned offset = 1;
    while (offset < STOCK_RECORD_SIZE) {
        unsigned room = NOR_PAGE_SIZE - ((address + offset) % NOR_PAGE_SIZE);
        unsigned length = STOCK_RECORD_SIZE - offset;
        if (length > room) {
            length = room;
        }
        if (!program(address + offset, record + offset, length)) {
            return false;
        }
        offset += length;
    }
    return read(address + 1, existing + 1, sizeof existing - 1) &&
           memcmp(existing + 1, record + 1, sizeof existing - 1) == 0 &&
           program(address, record, 1) &&
           read(address, existing, sizeof existing) && memcmp(existing, record, sizeof existing) == 0;
}

bool stock_tx_frequency_allowed(const uint8_t *settings, uint32_t frequency_10hz)
{
    /* Stock 0x08005F7C walks four exclusion ranges at settings + 0x8E. */
    if (frequency_10hz >= 10800000u && frequency_10hz <= 13600000u) {
        return false;
    }
    for (unsigned i = 0; i < 4; ++i) {
        const uint8_t *range = settings + 0x8e + i * 5;
        if (range[0] == 1 && frequency_10hz >= stock_le16(range + 1) * UINT64_C(100000) &&
            frequency_10hz <= stock_le16(range + 3) * UINT64_C(100000)) {
            return false;
        }
    }
    return true;
}

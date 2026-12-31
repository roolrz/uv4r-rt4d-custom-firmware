#ifndef RADIO_HF_TRANSFER_H
#define RADIO_HF_TRANSFER_H

#include "board.h"

enum {
    HF_EXT_HEADER_SIZE = 7,
    HF_ERASE_BODY_SIZE = 6,
    HF_WRITE_BODY_SIZE = 4101,
    HF_ERASE_OPCODE = 15,
    HF_WRITE_OPCODE = 7,
    HF_VERIFY_OPCODE = 16,
    HF_SECTOR_BYTES = 4096,
    HF_APP_FIRST = 0x011000,
    HF_APP_LAST = 0x185fff,
    HF_EXTENSION_FIRST = 0x187000,
    HF_EXTENSION_LAST = 0x18efff
};

/* Passive observer for FM100B V1.0.16 at 115200. Never strip or inject
 * bytes. A lost boundary disables automatic exit for this session. */
typedef struct {
    BoardBridgePhase phase;
    uint16_t offset;
    uint8_t header[13];
    uint8_t reply_size;
    bool expect_crc;
    bool unknown;
} HfTransfer;

static inline uint32_t hf_transfer_address(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* FM100B uses inclusive NOR addresses. Only recognize whole images and
 * individual sectors in them. This affects idle exit only, never forwarding. */
static inline bool hf_transfer_crc_request(const uint8_t *h)
{
    if (h[0] != 1 || h[1] != 0xe0 || h[2] != 0xfc || h[3] != 9 ||
        h[4] != HF_VERIFY_OPCODE) return false;
    uint32_t first = hf_transfer_address(h + 5);
    uint32_t last = hf_transfer_address(h + 9);
    if ((first == HF_APP_FIRST && last == HF_APP_LAST) ||
        (first == HF_EXTENSION_FIRST && last == HF_EXTENSION_LAST)) return true;
    return first % HF_SECTOR_BYTES == 0 && last - first == HF_SECTOR_BYTES - 1 &&
           ((first >= HF_APP_FIRST && last <= HF_APP_LAST) ||
            (first >= HF_EXTENSION_FIRST && last <= HF_EXTENSION_LAST));
}

static inline void hf_transfer_host(HfTransfer *t, uint8_t byte)
{
    static const uint8_t connect[] = {1, 0xe0, 0xfc, 1, 0};
    if (t->unknown) return;
    t->expect_crc = false;
    t->reply_size = 0;
    uint16_t i = t->offset++;
    if (i < sizeof t->header) t->header[i] = byte;
    if (t->phase <= BRIDGE_CONNECT && i < sizeof connect && byte == connect[i]) {
        if (t->offset == sizeof connect) {
            t->offset = 0;
            t->phase = BRIDGE_CONNECT;
        }
        return;
    }
    t->phase = BRIDGE_TRANSFER;
    if (t->offset < 8) return;
    const uint8_t *h = t->header;
    if (h[0] == 1 && h[1] == 0xe0 && h[2] == 0xfc && h[3] == 0xff && h[4] == 0xf4) {
        /* Extended frames include a 7-byte header. Skip entire payloads,
         * even when the last 13 bytes look exactly like a verify request. */
        unsigned size = h[5] | ((unsigned)h[6] << 8);
        if ((size == HF_ERASE_BODY_SIZE && h[7] == HF_ERASE_OPCODE) ||
            (size == HF_WRITE_BODY_SIZE && h[7] == HF_WRITE_OPCODE)) {
            if (t->offset == HF_EXT_HEADER_SIZE + size) t->offset = 0;
            return;
        }
    }
    if (t->offset < sizeof t->header) return;
    if (!hf_transfer_crc_request(h)) {
        t->unknown = true;
        return;
    }
    t->offset = 0;
    t->expect_crc = true;
}

static inline void hf_transfer_modem(HfTransfer *t, uint8_t byte)
{
    /* Another host byte cancels idle exit after a preflight or intermediate
     * CRC. Only the PC can validate the four CRC bytes against its image. */
    static const uint8_t prefix[] = {4, 14, 8, 1, 0xe0, 0xfc, HF_VERIFY_OPCODE};
    if (!t->expect_crc) return;
    if (t->reply_size < sizeof prefix && byte != prefix[t->reply_size]) {
        t->expect_crc = false;
        return;
    }
    if (++t->reply_size == sizeof prefix + 4) {
        t->expect_crc = false;
        t->phase = BRIDGE_CRC_REPLY;
    }
}
#endif

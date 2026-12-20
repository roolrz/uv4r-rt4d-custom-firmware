#include "dumper.h"

enum { REQUEST_MAGIC = 0x31554d44, REPLY_MAGIC = 0x31424d44 };
enum { OK, BAD_REQUEST, OUT_OF_RANGE, READ_FAILED, BAD_CHECKSUM };

typedef struct {
    uint32_t magic;
    uint32_t offset;
    uint16_t length;
    uint8_t region;
    uint8_t status;
} Header;

_Static_assert(sizeof(Header) == 12 && sizeof(DumpInfo) == 32, "Wire layout");

static uint32_t crc32(uint32_t crc, const void *data, size_t size)
{
    const uint8_t *bytes = data;
    while (size--) {
        crc ^= *bytes++;
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0);
        }
    }
    return crc;
}

int main(void)
{
    static uint8_t data[MAX_BLOCK];
    DumpInfo info;
    board_init(&info);
    uint32_t magic = 0;
    for (;;) {
        int value = uart_get();
        if (value < 0) {
            magic = 0;
            continue;
        }
        magic = (magic >> 8) | ((uint32_t)value << 24);
        if (magic != REQUEST_MAGIC) {
            continue;
        }
        struct {
            Header reply;
            uint32_t crc;
        } frame = {.reply.magic = magic};
        for (size_t i = 4; i < sizeof frame; ++i) {
            value = uart_get();
            if (value < 0) {
                break;
            }
            ((uint8_t *)&frame)[i] = (uint8_t)value;
        }
        magic = 0;
        if (value < 0) {
            continue;
        }
        uint8_t status = OK;
        const void *payload = data;
        if (~crc32(UINT32_MAX, &frame.reply, sizeof frame.reply) != frame.crc) {
            status = BAD_CHECKSUM;
        } else if (frame.reply.status || frame.reply.region >= REGION_COUNT ||
                   frame.reply.length > MAX_BLOCK) {
            status = BAD_REQUEST;
        } else if (frame.reply.region == INFO && frame.reply.offset == 0 &&
                   frame.reply.length == 0) {
            payload = &info;
            frame.reply.length = sizeof info;
        } else {
            uint32_t limit = frame.reply.region ? (&info.main_size)[frame.reply.region - 1] : 0;
            if (!frame.reply.length || frame.reply.offset >= limit ||
                frame.reply.length > limit - frame.reply.offset) {
                status = OUT_OF_RANGE;
            } else if (board_read(frame.reply.region, frame.reply.offset, data,
                                  frame.reply.length) != 0) {
                status = READ_FAILED;
            } else {
                led_progress();
            }
        }
        frame.reply.magic = REPLY_MAGIC;
        frame.reply.status = status;
        if (status) {
            frame.reply.length = 0;
        }
        frame.crc = ~crc32(crc32(UINT32_MAX, &frame.reply, sizeof frame.reply),
                           payload, frame.reply.length);
        if (uart_put(&frame.reply, sizeof frame.reply) == 0 &&
            uart_put(payload, frame.reply.length) == 0) {
            uart_put(&frame.crc, sizeof frame.crc);
        }
    }
}

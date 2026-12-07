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
    uint32_t sizes[] = {0, info.main_size, info.nor_size, info.boot_size, info.user_size};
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
        Header reply = {.magic = magic};
        uint32_t request_crc;
        for (size_t i = 4; i < sizeof reply + sizeof request_crc; ++i) {
            value = uart_get();
            if (value < 0) {
                break;
            }
            if (i < sizeof reply) {
                ((uint8_t *)&reply)[i] = (uint8_t)value;
            } else {
                ((uint8_t *)&request_crc)[i - sizeof reply] = (uint8_t)value;
            }
        }
        magic = 0;
        if (value < 0) {
            continue;
        }
        uint8_t status = OK;
        const void *payload = data;
        if (~crc32(UINT32_MAX, &reply, sizeof reply) != request_crc) {
            status = BAD_CHECKSUM;
        } else if (reply.status || reply.region >= REGION_COUNT || reply.length > MAX_BLOCK) {
            status = BAD_REQUEST;
        } else if (reply.region == INFO && reply.offset == 0 && reply.length == 0) {
            payload = &info;
            reply.length = sizeof info;
        } else if (!reply.length || reply.offset >= sizes[reply.region] ||
                   reply.length > sizes[reply.region] - reply.offset) {
            status = OUT_OF_RANGE;
        } else if (board_read(reply.region, reply.offset, data, reply.length) != 0) {
            status = READ_FAILED;
        } else {
            led_progress();
        }
        reply.magic = REPLY_MAGIC;
        reply.status = status;
        if (status) {
            reply.length = 0;
        }
        uint32_t reply_crc = ~crc32(crc32(UINT32_MAX, &reply, sizeof reply), payload, reply.length);
        if (uart_put(&reply, sizeof reply) == 0 && uart_put(payload, reply.length) == 0) {
            uart_put(&reply_crc, sizeof reply_crc);
        }
    }
}

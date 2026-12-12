/* Read-side model only. All transfers operate on a caller-provided fixture. */
#include "storage.h"

enum { LINE = 32, RECORD = 34 };

void read_physical(FlashReader *reader, uint8_t *out, uint32_t offset, unsigned n)
{
    if (!n)
        return;
    while (reader->status() >> 31) {}
    while (n) {
        unsigned skip = offset % LINE;
        uint32_t command = (reader->status() & 0x40000000u) | 0x25000000u;
        reader->select(command | (offset - skip));
        while (reader->status() >> 31) {}
        uint8_t line[LINE];
        for (unsigned i = 0; i < LINE; i += 4) {
            uint32_t word = reader->data();
            for (unsigned j = 0; j < 4; j++)
                line[i+j] = word >> (8*j);
        }
        for (unsigned i = skip; i < LINE && n; i++, n--, offset++)
            *out++ = line[i];
    }
}

/* 0x9e1d8. Preserve the original short, unaligned read behavior. A request
 * of at most 32 bytes is issued as a single physical span, even when that
 * span overlaps the two bytes between records. */
unsigned read_records(FlashReader *reader, int32_t offset, uint8_t *out, unsigned n)
{
    int32_t within = offset % LINE;
    uint32_t physical = (uint32_t)(offset / LINE) * RECORD + within;
    unsigned done = 0;
    if (within) {
        done = n <= LINE ? n : LINE - within;
        if (done)
            read_physical(reader, out, physical, done);
        physical += done + RECORD - LINE;
    }
    while (done < n) {
        unsigned chunk = n - done;
        if (chunk > LINE)
            chunk = LINE;
        read_physical(reader, out + done, physical, chunk);
        physical += RECORD;
        done += chunk;
    }
    return done;
}

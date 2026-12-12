/* Read-only discovery of the runtime partition list. Distinct from the
 * 20-byte descriptors at 0x159de0 and from the PC updater's sector list. */
#include <stdint.h>
#include <stddef.h>

typedef int (*Read)(int32_t, void *, unsigned);
typedef struct {
    char name[24];
    uint32_t base;
    int32_t size;
    uint32_t granularity, init;
    Read read;
} Device;
typedef struct {
    uint32_t tag;
    char name[24], device[24];
    int32_t offset;
    uint32_t size, reserved;
} Partition;
_Static_assert(sizeof(Partition) == 64 && offsetof(Partition, offset) == 52, "record");
_Static_assert(offsetof(Device, read) == 40, "read operation");

#define READY (*(volatile uint8_t *)0x421ec6)
#define LIST (*(Partition **)0x421ec8)
#define COUNT (*(unsigned *)0x421ecc)
#define MAGIC 0x45503130u
extern int compare_names(const char *, const char *, unsigned);
extern void *record_alloc(unsigned);
extern void record_free(void *);
extern void *record_resize(void *, unsigned);
extern void frame_fill(void *, int, unsigned);

const Device *find_storage(const char *name)
{
    const Device *plain = (const Device *)0x15ab4c;
    const Device *crc = (const Device *)0x15ab18;
    if (!compare_names(name, plain->name, 24))
        return plain;
    return compare_names(name, crc->name, 24) ? NULL : crc;
}

unsigned discover_partitions(void)
{
    if (READY)
        return COUNT;
    const Device *dev = find_storage((const char *)0x15b2d5);
    if (!dev || dev->size <= 0xf000)
        return COUNT;
    Partition *buffer = record_alloc(sizeof *buffer);
    if (!buffer)
        return COUNT;
    uint32_t tag;
    int32_t pos = 0xf000;
    for (;; pos--) {
        if (pos < 0 || dev->read(pos, &tag, 4) <= 0)
            goto done;
        if (tag == MAGIC)
            break;
    }
    unsigned n = 0;
    for (;;) {
        /* Original passes the record index as fill length. */
        frame_fill(buffer, 0, n);
        if (dev->read(pos - n * sizeof *buffer, buffer, sizeof *buffer) < 0)
            goto done;
        if (buffer->tag != MAGIC)
            break;
        LIST = record_resize(LIST, (n + 1) * sizeof *buffer);
        if (!LIST)
            goto done;
        LIST[n++] = *buffer;
    }
    if (!n)
        goto done;
    COUNT = n;
    for (unsigned i = 0; i < COUNT; i++) {
        const Device *owner = find_storage(LIST[i].device);
        if (owner && LIST[i].offset >= owner->size) {
            COUNT = 0;
            goto done;
        }
    }
    READY = 1;
done:
    record_free(buffer);
    return COUNT;
}

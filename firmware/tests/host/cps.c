#include "cps.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t reply[CPS_BLOCK_FRAME];
static size_t reply_size;
static bool test_writes;
static bool reject_sector;
static unsigned sector_calls;

static bool flash_read(uint32_t address, uint8_t *data, size_t size)
{
    if (address != 0x4000 || size != CPS_BLOCK_SIZE) {
        return false;
    }
    for (size_t i = 0; i < size; ++i) {
        data[i] = (uint8_t)i;
    }
    return true;
}

static bool write_reply(const uint8_t *bytes, size_t size)
{
    assert(size <= sizeof reply);
    memcpy(reply, bytes, size);
    reply_size = size;
    return true;
}

static bool write_sector(uint32_t address, const uint8_t data[CPS_SECTOR_SIZE])
{
    assert(address == 0x4000 && cps_writable_sector(address));
    for (unsigned i = 0; i < CPS_SECTOR_SIZE; ++i) {
        assert(data[i] == i / CPS_BLOCK_SIZE + 1u);
    }
    ++sector_calls;
    return !reject_sector;
}

static void send(Cps *cps, const uint8_t *bytes, size_t size, uint32_t time)
{
    const CpsIo io = {flash_read, write_reply, test_writes ? write_sector : NULL};
    reply_size = 0;
    for (size_t i = 0; i < size; ++i) {
        cps_receive(cps, io, bytes[i], time);
    }
}

static void send_block(Cps *cps, uint8_t cmd, uint16_t block)
{
    uint8_t packet[CPS_BLOCK_FRAME] = {cmd, (uint8_t)(block >> 8), (uint8_t)block};
    memset(packet + 3, (uint8_t)(block + 1), CPS_BLOCK_SIZE);
    uint8_t checksum = 0;
    for (unsigned i = 0; i < sizeof packet - 1; ++i) {
        checksum += packet[i];
    }
    packet[sizeof packet - 1] = checksum;
    send(cps, packet, sizeof packet, 600);
}

int main(void)
{
    static const uint8_t hello[] = {0x34, 0, 0, 0x10, 0x44};
    static const uint8_t exit[] = {0x34, 0, 0, 0xee, 0x22};
    static const uint8_t read[] = {0x52, 0, 0x10, 0x62};
    static const uint8_t bad_read[] = {0x52, 0, 0x11, 0x63};
    static const uint8_t bad_checksum[] = {0x52, 0, 0x10, 0};
    static const uint8_t write[CPS_BLOCK_FRAME] = {0x90, [CPS_BLOCK_FRAME - 1] = 0x90};
    Cps cps = {0};
    send(&cps, hello, sizeof hello, 0);
    assert(cps.connected && reply_size == 1 && reply[0] == 0x06);
    send(&cps, read, sizeof read, 10);
    assert(reply_size == CPS_BLOCK_FRAME && cps.blocks_read == 1);
    assert(memcmp(reply, read, 3) == 0 && reply[1027] == 0x62);
    for (size_t i = 0; i < CPS_BLOCK_SIZE; ++i) {
        assert(reply[3 + i] == (uint8_t)i);
    }
    send(&cps, bad_read, sizeof bad_read, 11);
    assert(reply_size == 1 && reply[0] == 0x4a);
    send(&cps, bad_checksum, sizeof bad_checksum, 12);
    assert(reply_size == 0 && cps.errors == 2);
    send(&cps, write, sizeof write, 13);
    assert(reply_size == 1 && reply[0] == 0x4a && cps.blocks_read == 1);
    send(&cps, exit, sizeof exit, 14);
    assert(!cps.connected && reply_size == 0);
    send(&cps, read, 2, 15);
    send(&cps, hello, sizeof hello, 515);
    assert(cps.connected && reply_size == 1 && reply[0] == 0x06);

    test_writes = true;
    send_block(&cps, 0x40, 0);
    assert(reply[0] == 0x4a && !sector_calls && !cps_writable_sector(0x0000));
    send_block(&cps, 0xa1, 0);
    assert(reply[0] == 0x4a && !sector_calls && !cps_writable_sector(0x19e000));
    send_block(&cps, 0x92, 4);
    assert(reply[0] == 0x4a && !sector_calls);
    send_block(&cps, 0x91, 0);
    assert(reply[0] == 0x06 && !sector_calls);
    send_block(&cps, 0x91, 2);
    assert(reply[0] == 0x4a && !sector_calls);
    send_block(&cps, 0x91, 1);
    assert(reply[0] == 0x06 && !sector_calls);
    send_block(&cps, 0x91, 2);
    assert(reply[0] == 0x06 && !sector_calls);
    reject_sector = true;
    send_block(&cps, 0x91, 3);
    assert(reply[0] == 0x4a && sector_calls == 1 && cps.sectors_written == 0);
    reject_sector = false;
    send_block(&cps, 0x91, 3);
    assert(reply[0] == 0x06 && sector_calls == 2 && cps.sectors_written == 1);
    send(&cps, exit, sizeof exit, 601);
    send_block(&cps, 0x91, 0);
    assert(reply[0] == 0x4a && sector_calls == 2);
    puts("CPS read, codeplug sector assembly, retry and protected range checks OK");
}

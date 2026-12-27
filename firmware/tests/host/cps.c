#include "cps.h"
#include "crc16.h"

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
    assert((address == 0x4000 || address == 0xf000 || address == 0x1e000 || address == 0x5e000 || address == 0xc6000) && cps_writable_sector(address));
    for (unsigned i = 0; i < CPS_SECTOR_SIZE; ++i) {
        assert(data[i] == i / CPS_BLOCK_SIZE + 1u + (address == 0xf000 ? 44u : 0u));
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
    static uint8_t cps_sector[CPS_SECTOR_SIZE];
    Cps cps = {.sector = cps_sector};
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
    static const uint8_t web[] = {0x34,'U','V',0x11,0xf0};
    send(&cps,hello,sizeof hello,700);
    send_block(&cps,0x91,44);
    assert(reply[0]==0x4a);
    send(&cps,web,sizeof web,701);
    assert(reply_size==7 && !memcmp(reply,"UV4R",4) && reply[4]==3 && reply[5]==1);
    const uint8_t stats[] = {0x34,'U','V',0x13,0xf2};
    cps.overrun = 0x1234;
    send(&cps,stats,sizeof stats,702);
    assert(reply_size==49 && !memcmp(reply,"UVRX",4) && reply[24]==0x34 && reply[25]==0x12);
    uint8_t sum=0;
    for (unsigned i=0; i<48; ++i) sum+=reply[i];
    assert(reply[48]==sum && !cps.crc_pending);
    send_block(&cps,0x91,44);
    assert(reply[0]==0x4a);
    const uint8_t invalid[] = {0x34,0,0,0x12,0x46};
    send(&cps,invalid,sizeof invalid,702);
    for (unsigned b=44; b<48; ++b) send_block(&cps,0x91,b);
    assert(reply[0]==0x4a && sector_calls==2);
    send(&cps,hello,sizeof hello,703);
    send(&cps,web,sizeof web,704);
    const uint8_t crc[] = {0x34,198,237,0x12,249};
    send(&cps,crc,sizeof crc,705);
    assert(reply[0]==6);
    send_block(&cps,0x92,0);
    assert(reply[0]==0x4a);
    send_block(&cps,0x91,44);
    send_block(&cps,0x91,46);
    assert(reply[0]==0x4a);
    for (unsigned b=45; b<48; ++b) send_block(&cps,0x91,b);
    assert(reply[0]==6 && sector_calls==3);
    static const struct { uint8_t cmd; unsigned sector; unsigned limit; } parts[] = {
        {0x93, 0x1e, 128}, {0x94, 0x5e, 208}, {0x95, 0xc6, 20}
    };
    for (unsigned part=0; part<sizeof parts / sizeof parts[0]; ++part) {
        uint8_t cmd=parts[part].cmd;
        unsigned sector=parts[part].sector;
        uint8_t image[CPS_SECTOR_SIZE];
        for (unsigned i=0;i<sizeof image;++i) image[i]=1+i/CPS_BLOCK_SIZE;
        uint16_t sum16=packet_crc(image,sizeof image,0xffffu^sector);
        uint8_t arm[]={0x34,sum16>>8,sum16,0x12,0};
        for (unsigned i=0;i<4;++i) arm[4]+=arm[i];
        send(&cps,arm,sizeof arm,706);
        send_block(&cps,cmd,parts[part].limit);
        assert(reply[0]==0x4a);
        for (unsigned i=0;i<4;++i) send_block(&cps,cmd,i);
        assert(reply[0]==6 && sector_calls==4+part);
    }
    send(&cps,exit,sizeof exit,800);
    assert(!cps.web_session);
    puts("CPS read, codeplug sector assembly, retry and protected range checks OK");
}

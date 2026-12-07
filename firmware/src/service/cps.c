#include "cps.h"

#include <string.h>

enum { CPS_CONTROL = 0x34, CPS_READ = 0x52, CPS_ACK = 0x06, CPS_REJECT = 0x4a };
enum { BLOCKS_PER_SECTOR = CPS_SECTOR_SIZE / CPS_BLOCK_SIZE };

/* V3.16 codeplug parts 90–98. The remaining commands include calibration and factory resources. */
static const struct {
    uint32_t base;
    uint8_t sectors;
} codeplug_parts[] = {
    {0x002000, 1}, {0x004000, 12}, {0x01c000, 1}, {0x01e000, 32}, {0x05e000, 52},
    {0x0c6000, 5}, {0x0d0000, 3}, {0x0d6000, 1}, {0x0f0000, 1}
};

bool cps_writable_sector(uint32_t address)
{
    if (address % CPS_SECTOR_SIZE) {
        return false;
    }
    for (unsigned i = 0; i < sizeof codeplug_parts / sizeof codeplug_parts[0]; ++i) {
        uint32_t base = codeplug_parts[i].base;
        if (address >= base && address < base + codeplug_parts[i].sectors * CPS_SECTOR_SIZE) {
            return true;
        }
    }
    return false;
}

static uint8_t sum8(const uint8_t *bytes, size_t size)
{
    /* Stock 0x0801096A computes a plain eight-bit sum. */
    uint8_t sum = 0;
    for (size_t i = 0; i < size; ++i) {
        sum += bytes[i];
    }
    return sum;
}

static void reply_byte(Cps *cps, CpsIo io, uint8_t byte)
{
    if (!io.reply(&byte, 1)) {
        ++cps->errors;
    }
}

static bool write_block(Cps *cps, CpsIo io, const uint8_t *frame)
{
    unsigned command = frame[0];
    unsigned block = ((unsigned)frame[1] << 8) | frame[2];
    if (!io.write_sector || !cps->connected || command < 0x90u ||
        command - 0x90u >= sizeof codeplug_parts / sizeof codeplug_parts[0]) {
        return false;
    }
    unsigned part = command - 0x90u;
    if (block >= codeplug_parts[part].sectors * BLOCKS_PER_SECTOR) {
        return false;
    }
    if (block == 0 && cps->write_next % BLOCKS_PER_SECTOR == 0) {
        cps->write_command = (uint8_t)command;
        cps->write_next = 0;
    }
    if (command != cps->write_command || block != cps->write_next) {
        return false;
    }
    unsigned part_block = block % BLOCKS_PER_SECTOR;
    memcpy(cps->sector + part_block * CPS_BLOCK_SIZE, frame + 3, CPS_BLOCK_SIZE);
    if (part_block == BLOCKS_PER_SECTOR - 1u) {
        uint32_t address = codeplug_parts[part].base + block / BLOCKS_PER_SECTOR * CPS_SECTOR_SIZE;
        if (!io.write_sector(address, cps->sector)) {
            return false;
        }
        ++cps->sectors_written;
    }
    ++cps->write_next;
    return true;
}

static void dispatch(Cps *cps, CpsIo io)
{
    uint8_t *frame = cps->bytes;
    if (frame[0] == CPS_CONTROL) {
        /* Stock 0x080196A0 acknowledges normal programming entry. */
        if (frame[3] == 0x10) {
            cps->connected = true;
            cps->write_command = 0;
            cps->write_next = 0;
            reply_byte(cps, io, CPS_ACK);
        } else if (frame[3] == 0xee) {
            if (cps->write_next % BLOCKS_PER_SECTOR) {
                ++cps->errors;
            }
            cps->connected = false;
            cps->write_command = 0;
            cps->write_next = 0;
        } else {
            reply_byte(cps, io, CPS_REJECT);
        }
    } else if (frame[0] == CPS_READ) {
        /* Stock 0x08018800 replies with the original header and one raw NOR block. */
        uint32_t block = ((uint32_t)frame[1] << 8) | frame[2];
        if (io.read_flash(block * CPS_BLOCK_SIZE, frame + 3, CPS_BLOCK_SIZE)) {
            frame[CPS_BLOCK_FRAME - 1] = sum8(frame, CPS_BLOCK_FRAME - 1);
            if (io.reply(frame, CPS_BLOCK_FRAME)) {
                ++cps->blocks_read;
            } else {
                ++cps->errors;
            }
        } else {
            ++cps->errors;
            reply_byte(cps, io, CPS_REJECT);
        }
    } else {
        bool written = write_block(cps, io, frame);
        if (!written) {
            ++cps->errors;
        }
        reply_byte(cps, io, written ? CPS_ACK : CPS_REJECT);
    }
}

void cps_receive(Cps *cps, CpsIo io, uint8_t byte, uint32_t now_ms)
{
    if (now_ms - cps->last_byte_ms >= 500u) {
        cps->used = 0;
    }
    cps->last_byte_ms = now_ms;
    if (cps->used == 0) {
        if (byte == CPS_CONTROL) {
            cps->expected = 5;
        } else if (byte == CPS_READ) {
            cps->expected = 4;
        } else if (byte == 0x40 || (byte >= 0x90 && byte <= 0xa5)) {
            cps->expected = CPS_BLOCK_FRAME;
        } else {
            return;
        }
    }
    cps->bytes[cps->used++] = byte;
    if (cps->used == cps->expected) {
        cps->used = 0;
        if (sum8(cps->bytes, cps->expected - 1u) == byte) {
            dispatch(cps, io);
        } else {
            ++cps->errors;
        }
    }
}

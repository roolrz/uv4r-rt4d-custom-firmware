#include "cps.h"
#include "crc16.h"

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
    if (!io.write_sector || !cps->sector || !cps->connected || command < 0x90u ||
        command - 0x90u >= sizeof codeplug_parts / sizeof codeplug_parts[0]) {
        return false;
    }
    unsigned part = command - 0x90u;
    if (block >= codeplug_parts[part].sectors * BLOCKS_PER_SECTOR) {
        return false;
    }
    /* Only a negotiated browser session may start at an arbitrary sector.
     * Keep the stock sequential protocol and never skip blocks within a sector. */
    /* Web CPS v3: settings, channels, zones, DMR contacts and RX groups. */
    if (cps->web_session && (!cps->crc_pending ||
        (command != 0x90 && command != 0x91 && command != 0x93 && command != 0x94 && command != 0x95))) return false;
    if ((block == 0 || (cps->web_session && block % BLOCKS_PER_SECTOR == 0)) &&
        cps->write_next % BLOCKS_PER_SECTOR == 0) {
        cps->write_command = (uint8_t)command;
        cps->write_next = (uint16_t)block;
    }
    if (command != cps->write_command || block != cps->write_next) {
        return false;
    }
    unsigned part_block = block % BLOCKS_PER_SECTOR;
    memcpy(cps->sector + part_block * CPS_BLOCK_SIZE, frame + 3, CPS_BLOCK_SIZE);
    if (part_block == BLOCKS_PER_SECTOR - 1u) {
        uint32_t address = codeplug_parts[part].base + block / BLOCKS_PER_SECTOR * CPS_SECTOR_SIZE;
        if (cps->web_session) {
            /* Bind the CRC to the physical sector, before any erase. */
            cps->crc_pending = false;
            uint16_t seed = 0xffffu ^ (address / CPS_SECTOR_SIZE);
            if (packet_crc(cps->sector, CPS_SECTOR_SIZE, seed) != cps->sector_crc) return false;
        }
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
        if (frame[3] == 0x11 && frame[1] == 'U' && frame[2] == 'V' && cps->connected &&
            cps->write_next % BLOCKS_PER_SECTOR == 0) {
            uint8_t info[] = {'U','V','4','R',3,io.write_sector != NULL,0};
            info[6] = sum8(info,6);
            cps->crc_pending = false;
            cps->web_session = io.reply(info,sizeof info);
            if (!cps->web_session) ++cps->errors;
        } else if (frame[3] == 0x13 && frame[1] == 'U' && frame[2] == 'V' && cps->web_session) {
            /* Read-only counters, reset on entering the CPS screen. */
            uint32_t stats[] = {cps->received, cps->blocks_read, cps->errors, cps->partial_frames,
                                cps->tx_failures, cps->overrun, cps->line_errors, cps->full, cps->peak,
                                cps->copy_overlaps, cps->copy_peak};
            uint8_t reply[5 + sizeof stats] = {'U','V','R','X'};
            for (unsigned i = 0; i < sizeof stats; ++i)
                reply[4+i] = (uint8_t)(stats[i/4] >> (8u * (i%4)));
            reply[sizeof reply-1] = sum8(reply, sizeof reply-1);
            if (!io.reply(reply, sizeof reply)) ++cps->errors;
        } else if (frame[3] == 0x12 && cps->web_session && io.write_sector &&
                   cps->write_next % BLOCKS_PER_SECTOR == 0) {
            cps->sector_crc = (uint16_t)(frame[1] << 8 | frame[2]);
            cps->crc_pending = true;
            reply_byte(cps, io, CPS_ACK);
        } else if (frame[3] == 0x10) {
            cps->web_session = false;
            cps->connected = true;
            cps->write_command = 0;
            cps->write_next = 0;
            reply_byte(cps, io, CPS_ACK);
        } else if (frame[3] == 0xee) {
            if (cps->write_next % BLOCKS_PER_SECTOR) {
                ++cps->errors;
            }
            cps->connected = false;
            cps->web_session = false;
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
                ++cps->tx_failures;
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
    ++cps->received;
    if (now_ms - cps->last_byte_ms >= 500u) {
        if (cps->used) ++cps->partial_frames;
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

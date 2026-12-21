#include "resume.h"
#include "crc16.h"
#include <string.h>

_Static_assert(RESUME_END == 0x14c000 && NOR_PAGE_SIZE % RESUME_BYTES == 0, "resume layout");

static bool blank(const uint8_t *data, unsigned size)
{
    while (size--) if (*data++ != 0xff) return false;
    return true;
}

bool selection_equal(const Selection *a, const Selection *b)
{
    if (a->active != b->active || a->lang != b->lang) return false;
    for (unsigned i=0; i<2; ++i)
        if (a->slot[i]!=b->slot[i] || a->zone[i]!=b->zone[i] || a->vfo[i]!=b->vfo[i]) return false;
    return true;
}

static bool valid(const Selection *s)
{
    if (s->active > 1 || s->lang > RESUME_LANG_MAX) return false;
    for (unsigned i=0; i<2; ++i) {
        if (s->slot[i] >= STOCK_CHANNEL_COUNT && !(s->vfo[i] && s->slot[i] == UINT16_MAX)) return false;
        if (s->zone[i] != ALL_CHANNELS && s->zone[i] >= STOCK_ZONE_COUNT) return false;
    }
    return true;
}

/* CH1, flags (bits 0..2 active/vfo, bits 3..4 lang pref), LE sequence, two slots, two zones, CRC-16/X.25. */
static void encode(uint8_t *p, const Selection *s, uint32_t sequence)
{
    memcpy(p, "CH1", 3);
    p[3] = s->active | (s->vfo[0] << 1) | (s->vfo[1] << 2) | ((s->lang & 3u) << 3);
    for (unsigned i=0; i<4; ++i) p[4+i] = sequence >> (8*i);
    for (unsigned i=0; i<2; ++i) {
        p[8+2*i] = s->slot[i];
        p[9+2*i] = s->slot[i] >> 8;
        p[12+i] = s->zone[i];
    }
    unsigned crc = packet_crc(p,14,0xffff);
    p[14] = crc;
    p[15] = crc >> 8;
}

static bool decode(const uint8_t *p, Selection *s)
{
    if ((p[3] & ~0x1fu) != 0 || stock_le16(p+14) != packet_crc(p,14,0xffff)) return false;
    s->active = p[3] & 1;
    s->lang = (p[3] >> 3) & 3u;
    for (unsigned i=0; i<2; ++i) {
        s->vfo[i] = (p[3] & (2u << i)) != 0;
        s->slot[i] = stock_le16(p+8+2*i);
        s->zone[i] = p[12+i];
    }
    return valid(s);
}

bool resume_open(ResumeLog *log, ResumeIo io)
{
    *log = (ResumeLog){.io=io};
    uint8_t page[NOR_PAGE_SIZE];
    bool safe = true;
    bool partial_header = false;
    for (unsigned bank=0; bank<2; ++bank) {
        unsigned base = RESUME_BASE + bank * NOR_SECTOR_SIZE;
        for (unsigned offset=0; offset<NOR_SECTOR_SIZE; offset+=sizeof page) {
            if (!io.read(base+offset,page,sizeof page)) return false;
            for (unsigned i=0; i<sizeof page; i+=RESUME_BYTES) {
                const uint8_t *p = page+i;
                if (blank(p,RESUME_BYTES)) continue;
                log->used[bank] = offset+i+RESUME_BYTES;
                if (memcmp(p,"CH1",3)) {
                    /* A cut after byte 1 or 2 is only recognizable in an
                     * established journal. Keep rejecting other foreign data. */
                    if ((p[0]=='C' && blank(p+1,RESUME_BYTES-1)) ||
                        (!memcmp(p,"CH",2) && blank(p+2,RESUME_BYTES-2)))
                        partial_header = true;
                    else safe = false;
                    continue;
                }
                Selection state = {0};
                if (!decode(p,&state)) continue; /* Torn write, consume its slot. */
                uint32_t sequence = stock_le32(p+4);
                if (!log->valid || (int32_t)(sequence-log->sequence)>0) {
                    log->bank = bank;
                    log->sequence = sequence;
                    log->saved = state;
                    log->valid = true;
                }
            }
        }
    }
    log->writable = safe && (!partial_header || log->valid);
    return log->valid;
}

bool resume_save(ResumeLog *log, const Selection *state)
{
    if (!valid(state)) return false;
    if (log->valid && selection_equal(state,&log->saved)) return true;
    if (!log->writable) return false;
    unsigned bank = log->bank;
    if (log->used[bank] == NOR_SECTOR_SIZE) {
        bank ^= 1u;
        /* The newest verified record always stays in the other sector. */
        if (log->used[bank]) {
            if (!log->valid || !log->io.erase(RESUME_BASE + bank * NOR_SECTOR_SIZE)) goto failed;
            log->used[bank] = 0;
        }
    }
    uint32_t address = RESUME_BASE + bank * NOR_SECTOR_SIZE + log->used[bank];
    uint8_t record[RESUME_BYTES], check[RESUME_BYTES];
    encode(record,state,log->sequence+1u);
    if (!log->io.read(address,check,sizeof check) || !blank(check,sizeof check) ||
        !log->io.program(address,record,sizeof record) ||
        !log->io.read(address,check,sizeof check) || memcmp(check,record,sizeof check)) goto failed;
    log->used[bank] += RESUME_BYTES;
    log->bank = bank;
    ++log->sequence;
    log->saved = *state;
    log->valid = true;
    return true;
failed:
    log->writable = false; /* Rescan before reusing any partially programmed slot. */
    return false;
}

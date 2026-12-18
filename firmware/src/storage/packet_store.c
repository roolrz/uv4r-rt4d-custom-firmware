#include "packet_store.h"
#include <string.h>

static bool field(char *out, const uint8_t *data, size_t size, bool (*valid)(const char *))
{
    if (!memchr(data,0,size)) return false;
    memcpy(out,data,size);
    return !*out || valid(out);
}

bool packet_store_decode(PacketConfig *config, const uint8_t data[PACKET_STORE_SIZE])
{
    if (memcmp(data,"UV4X",4) || data[4]!=1 ||
        data[5]!=0xff ||
        packet_crc(data,126,0xffff)!=(data[126] | data[127]<<8)) return false;
    PacketConfig next = {.mode=PACKET_OFF, .id=data[6] | data[7]<<8};
    if (!field(next.call,data+8,sizeof next.call,aprs_call) ||
        !field(next.target,data+18,sizeof next.target,aprs_call) ||
        !field(next.position,data+28,sizeof next.position,aprs_position) ||
        !field(next.text,data+48,sizeof next.text,aprs_message)) return false;
    *config=next;
    return true;
}

bool mdc_map_decode(MdcMap *map, const uint8_t data[MDC_STORE_SIZE])
{
    const unsigned end = MDC_STORE_SIZE - 2;
    if (memcmp(data, "UV4M", 4) || data[4] != 1 || data[5] != 0xff ||
        packet_crc(data, end, 0xffff) != (data[end] | data[end+1] << 8)) {
        memset(map, 0, sizeof *map);
        return false;
    }
    memcpy(map->bits, data + 6, sizeof map->bits);
    return true;
}

bool mdc_map_enabled(const MdcMap *map, unsigned slot)
{
    return slot < MDC_MAP_BYTES * 8 && (map->bits[slot / 8] & (1u << (slot % 8)));
}

static bool erased(const uint8_t *data, unsigned size)
{
    while (size--) if (*data++ != 255) return false;
    return true;
}

static bool checked(const uint8_t *p, unsigned n)
{
    return packet_crc(p,n,0xffff) == (p[n] | p[n+1]<<8);
}

bool packet_path_decode(PacketConfig *config, const uint8_t *data)
{
    if (erased(data,PATH_SIZE)) return true;
    char via[2][10];
    if (memcmp(data,"UV4D",4) || data[4]!=1 || data[5]!=255 || !checked(data,30) ||
        !erased(data+26,4) || !field(via[0],data+6,10,aprs_call) ||
        !field(via[1],data+16,10,aprs_call) || (!via[0][0] && via[1][0])) return false;
    memcpy(config->via,via,sizeof via);
    return true;
}

static unsigned choice(const PacketModes *m, unsigned slot)
{
    return (m->bits[slot/2] >> (4*(slot%2))) & 15u;
}

PacketMode packet_mode(const PacketModes *m, const MdcMap *legacy, unsigned slot)
{
    if (slot>=MODES_BYTES*2) return PACKET_OFF;
    unsigned level=choice(m,slot);
    if (level) return (PacketMode)(level-1);
    return mdc_map_enabled(legacy,slot) ? MDC_ID : PACKET_OFF;
}

void packet_mode_set(PacketModes *m, unsigned slot, PacketMode mode)
{
    unsigned shift=4*(slot%2);
    uint8_t *pair=&m->bits[slot/2];
    *pair=(*pair & ~(15u<<shift)) | ((mode+1u)<<shift);
}

void packet_mode_record(uint8_t bytes[4], unsigned slot, PacketMode mode)
{
    unsigned word=0xa000u | (mode<<10) | slot;
    bytes[0]=word;
    bytes[1]=word>>8;
    unsigned crc=packet_crc(bytes,2,0xffff);
    bytes[2]=crc;
    bytes[3]=crc>>8;
}

bool packet_modes_decode(PacketModes *m, const uint8_t *data)
{
    memset(m,0,sizeof *m);
    if (!erased(data,MODES_LOG)) {
        if (memcmp(data,"UV4A",4) || data[4]!=1 || data[5]!=255 || !checked(data,MODES_LOG-2))
            goto invalid;
        memcpy(m->bits,data+6,MODES_BYTES);
        for (unsigned i=0;i<2*MODES_BYTES;++i)
            if (choice(m,i)>APRS_LISTEN+1) goto invalid;
    }
    for (m->next=MODES_LOG;m->next<MODES_SIZE;m->next+=4) {
        const uint8_t *p=data+m->next;
        if (erased(p,4)) {
            if (!erased(p,MODES_SIZE-m->next)) goto invalid;
            break;
        }
        unsigned word=p[0] | p[1]<<8, mode=(word>>10)&7;
        if ((word&0xe000)!=0xa000 || mode>APRS_LISTEN || !checked(p,2)) goto invalid;
        packet_mode_set(m,word&1023,(PacketMode)mode);
    }
    return true;
invalid:
    memset(m,0,sizeof *m);
    m->next=MODES_SIZE;
    return false;
}

#include "codeplug.h"
#include <string.h>

static uint32_t le16(const uint8_t *p) { return p[0]|p[1]<<8; }
static uint32_t le32(const uint8_t *p) { return le16(p)|(le16(p+2)<<16); }

static uint32_t tone(const Codeplug *book,unsigned type,unsigned number)
{
    if (!number) return UINT32_MAX;
    if (type==1 && number<=51 && book->ctcss)
        return le16(book->ctcss+2*(number-1));
    if ((type==2 || type==3) && number<=104 && book->dcs)
        return le32(book->dcs+4*(number-1));
    return UINT32_MAX;
}

/* 0x72c90. The two tone selectors refer to tables copied at startup. */
uint32_t channel_query(const Codeplug *b,unsigned index,unsigned field)
{
    if (!b || !b->config || index>=CHANNEL_COUNT ||
        b->size<CHANNEL_BASE+(index+1)*CHANNEL_SIZE) return UINT32_MAX;
    const uint8_t *p=b->config+CHANNEL_BASE+index*CHANNEL_SIZE;
    switch (field) {
    case CHANNEL_ID: return le16(p);
    case CHANNEL_MODE: return p[2]>=1 && p[2]<=4 ? p[2] : 0;
    case CALL_PERMISSION: return p[7];
    case 3: return le32(p+16);
    case 4: return le32(p+20);
    case 5: return p[24];
    case CHANNEL_POWER: return p[8];
    case 7: return p[34];
    case 8: return p[33]>>4;
    case 9: return p[33]&15;
    case 10: return p[36];
    case 11: return 0;
    case 13: return p[6];
    case 14: return !p[5];
    case 15: return p[14];
    case 16: return p[42];
    case CONTACT_NUMBER: return p[38];
    case 18: return p[37];
    case 19: return p[27];
    case FIRST_TONE: return tone(b,p[27],p[28]);
    case 21: return p[29];
    case SECOND_TONE: return tone(b,p[29],p[30]);
    case 23: return 1;
    case 24: return p[32];
    case 25: return p[31];
    case 26: return p[9]*10000u;
    case 27: return p[11]*1000u;
    case 28: return p[10]*1000u;
    case 29: return p[12]*1000u;
    case 30: return p[43];
    case 34: return p[4];
    case 35: return p[3];
    case CALL_OPTION: return p[41];
    case 38: return p[40];
    case 41: return p[25];
    default: return UINT32_MAX;
    }
}

/* 0x66b78 indexes the compacted list of occupied slots, starting at 1.
 * The original zero ordinal reads outside its stack array. Reject it. */
unsigned contact_index(const Codeplug *b,unsigned ordinal)
{
    if (!ordinal || !b || !b->config || b->size<CONTACT_BASE+CONTACT_COUNT*CONTACT_SIZE)
        return 255;
    for (unsigned i=0;i<CONTACT_COUNT;i++)
        if (b->config[CONTACT_BASE+i*CONTACT_SIZE] && !--ordinal) return i;
    return 255;
}

unsigned selected_channel(unsigned scan,unsigned alternate,unsigned primary,
                          unsigned secondary,unsigned scanning)
{
    return scan ? scanning : alternate ? secondary : primary;
}

int load_channel(Controller *c,const Codeplug *b,unsigned index)
{
    if (!c || !b || !b->config || index>=CHANNEL_COUNT || b->size<CONFIG_SIZE) return 0;
    const uint8_t *p=b->config;
    c->scan_index=index;
    c->channel_id=channel_query(b,index,CHANNEL_ID);
    c->mode=channel_query(b,index,CHANNEL_MODE);
    c->allow_call=channel_query(b,index,CALL_PERMISSION);
    c->power=channel_query(b,index,CHANNEL_POWER);
    c->call_option=channel_query(b,index,CALL_OPTION);
    c->access=le16(p+CHANNEL_BASE+index*CHANNEL_SIZE+47);
    c->self_id=le32(p+82);
    c->tone=p[96];
    c->manual=p[7169];
    memcpy(c->keys,p+152,sizeof c->keys);
    for (unsigned i=0;i<256;i++) c->records[i]=le16(p+CHANNEL_BASE+i*CHANNEL_SIZE);
    for (unsigned i=0;i<16;i++) c->bank[i]=le16(p+10054+2*i);
    c->default_id=le32(p+CONTACT_BASE+18);
    c->contact_index=contact_index(b,channel_query(b,index,CONTACT_NUMBER));
    c->contact_valid=c->contact_kind=c->contact_id=0;
    if (c->contact_index!=255) {
        const uint8_t *entry=p+CONTACT_BASE+CONTACT_SIZE*c->contact_index;
        c->contact_valid=entry[0];
        c->contact_kind=entry[1];
        c->contact_id=le32(entry+18);
    }
    return 1;
}

/* 0x73168 always submits the block, even for an unrecognized selector.
 * A block starts sixteen bytes before the first channel ID in that block. */
int edit_channel(uint8_t *config,size_t size,unsigned index,unsigned field,
                 uint32_t value,ConfigBlock *block)
{
    if (!config || size<CONFIG_SIZE || index>=CHANNEL_COUNT || !block) return 0;
    uint8_t *p=config+CHANNEL_BASE+index*CHANNEL_SIZE;
    static const uint8_t offsets[38]={
        [1]=2,[2]=7,[5]=24,[6]=8,[7]=34,[10]=36,[14]=5,[15]=14,
        [17]=38,[19]=27,[20]=28,[21]=29,[22]=30,[26]=9,[30]=43,[37]=41
    };
    if (field==3 || field==4) {
        for(unsigned i=0;i<4;i++) p[(field==3 ? 16 : 20)+i]=value>>(8*i);
    } else if (field==13) {
        if (value<2) p[7]=value+1;
    } else if (field<sizeof offsets && offsets[field]) p[offsets[field]]=value;
    unsigned page=index/16;
    *block=(ConfigBlock){546+page,CHANNEL_BASE-16+page*1072,1072,1};
    return 1;
}

/* 0x734e0. Group entries refer to stored contact keys, not ordinal positions.
 * Preserve the original ordering and duplicate references. An absent group
 * clears the previous array. An active group overwrites only the used prefix. */
int receive_group(const Codeplug *b,unsigned index,uint32_t ids[64],unsigned *count)
{
    if (!ids || !count) return 0;
    unsigned number=channel_query(b,index,18);
    enum { GROUP_BASE=6064, GROUP_BYTES=34 };
    if (number>(10052-GROUP_BASE)/GROUP_BYTES) return 0;
    const uint8_t *group=number ? b->config+GROUP_BASE+(number-1)*GROUP_BYTES : NULL;
    *count=0;
    if (!group || !group[0] || !group[1]) {
        memset(ids,0,64*sizeof *ids);
        return 1;
    }
    uint32_t matches[64];
    unsigned used=0;
    for(unsigned i=0;i<16;i++) {
        unsigned key=group[18+i];
        if (!key || key==255) continue;
        for(unsigned j=0;j<CONTACT_COUNT;j++) {
            const uint8_t *p=b->config+CONTACT_BASE+j*CONTACT_SIZE;
            if (p[0]==key && p[1]==2) {
                if (used==64) return 0;
                matches[used++]=le32(p+18);
            }
        }
    }
    memcpy(ids,matches,used*sizeof *ids);
    *count=used;
    return 1;
}

/* 0x73404. The arguments point to the count bytes at 0x42e60b and
 * 0x42e156 respectively. The second byte is not part of the first word. */
int select_band_list(const Codeplug *b,unsigned index,BandList lower,BandList upper,
                     uint32_t *out,size_t capacity)
{
    if (!b || index>=CHANNEL_COUNT || b->size<CONFIG_SIZE || !b->config) return -1;
    BandList selected=channel_query(b,index,4)>=300000000 ? upper : lower;
    if (!selected.data || !selected.size) return -1;
    unsigned n=selected.data[0];
    if (n && (!out || n>capacity || 2+4*n>selected.size)) return -1;
    for(unsigned i=0;i<n;i++) out[i]=le32(selected.data+2+4*i);
    return (int)n;
}

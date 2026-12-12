#include "kv40.h"
#include "nv.h"
#include <string.h>

uint32_t kv_crc_step(uint32_t crc,const uint8_t *bytes,unsigned n)
{
    while(n--) {
        crc^=*bytes++;
        for(unsigned i=0;i<8;i++) crc=(crc>>1)^((0u-(crc&1))&0xedb88320u);
    }
    return crc;
}

static void put32(uint8_t *p,uint32_t v)
{
    for(unsigned i=0;i<4;i++) p[i]=v>>(8*i);
}

/* 0x9c74c. Flash programming clears one additional state bit. */
static int mark(KvSector *s,uint32_t offset,unsigned state)
{
    uint8_t mask=255u^(128u>>(state-1));
    return s->write(s->context,offset,&mask,1);
}

/* 0x9d0e0 / 0x9c7c8. Caller supplies a sector reserved for this record. */
int kv_append(KvSector *s,const char *name,const uint8_t *value,uint32_t size)
{
    size_t n=strlen(name);
    if(n>32) return NV_MISSING;
    if(size>4080-24-n) return NV_FULL;
    if(size && !value) return NV_INVALID;
    unsigned total=24+n+size;
    uint32_t pos=s->end;
    void *ctx=s->context;
    if(pos==UINT32_MAX && s->reserve) pos=s->reserve(ctx,total);
    if(pos==UINT32_MAX || pos<s->base || pos-s->base>4096-total) return NV_FULL;
    int close=s->state==2 && (s->free_bytes<=55 || s->free_bytes-total<=55);
    int rc=0;
    if(s->state==1) rc=mark(s,s->base,2);
    if(close) {
        rc=mark(s,s->base,3);
        s->boundary(ctx,s->base,s->base+4096);
    }
    if(rc) return rc;

    uint8_t h[24];
    memset(h,255,sizeof h);
    memcpy(h+4,"KV40",4);
    put32(h+8,total);
    h[16]=n;
    put32(h+20,size);
    uint32_t crc=kv_crc_step(UINT32_MAX,h+16,8);
    crc=kv_crc_step(crc,(const uint8_t *)name,n);
    put32(h+12,~kv_crc_step(crc,value,size));
    rc=mark(s,pos,1);
    if(rc) return rc;
    rc=s->write(ctx,pos+4,h+4,20);
    if(rc) return rc;
    rc=s->write(ctx,pos+24,(const uint8_t *)name,n);
    /* The original updates both caches before testing the key write. */
    if(!close) s->boundary(ctx,s->base,pos+total);
    s->cache(ctx,name,pos);
    if(rc) return rc;
    rc=s->write(ctx,pos+24+n,value,size);
    if(rc) return rc;
    rc=mark(s,pos,2);
    if(!rc && close) s->collect=1;
    return rc;
}

/* 0x9c980. UINT32_MAX selects lookup by key. A replacement must leave the
 * newly cached record intact when the old one reaches state 4. */
int kv_retire(KvSector *s,const char *name,uint32_t pos,int final)
{
    void *ctx=s->context;
    if(pos==UINT32_MAX && s->find) pos=s->find(ctx,name);
    if(pos==UINT32_MAX) return NV_MISSING;
    int rc=mark(s,pos,final ? 4 : 3);
    if(final) {
        if(!rc && !(s->replacing&1)) s->cache(ctx,name,UINT32_MAX);
        s->replacing=0;
    } else s->replacing=1;
    uint32_t flag=(pos&~4095u)+1;
    if(!rc && (s->read_flag(ctx,flag)&0xe0)==0x60) rc=mark(s,flag,2);
    return rc;
}

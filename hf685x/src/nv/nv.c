#include "nv.h"
#include <string.h>

/* 0x83ea8. Only the two numbered families append a decimal index. */
int nv_name(uint16_t key,char name[40])
{
    static const struct { uint16_t key; const char *name; } items[]={
        {501,"WF_VERSION"},{502,"GLOBAL"},{503,"SYSINFO"},{504,"SYSSET"},
        {505,"BUTTON"},{506,"VOCKEY"},{507,"CONTACTFIR"},{508,"CONTACTSEC"},
        {509,"CONTACTTHI"},{510,"GROUPLIST"},{511,"EMGLIST"},{512,"SCANSET"},
        {545,"ZONE"},{562,"TEXTLIST"},{818,"CALI"},{819,"CODEC"},
        {820,"CODECGAIN"},{1091,"CODEC_V"},{1092,"ROAM_LIST_ATC"}
    };
    unsigned n;
    if (key>=513 && key<=544) { strcpy(name,"SCAN_"); n=key-513; }
    else if (key>=546 && key<=561) { strcpy(name,"CHANNELG_"); n=key-546; }
    else {
        for (unsigned i=0;i<sizeof items/sizeof *items;i++)
            if (key==items[i].key) { strcpy(name,items[i].name); return 1; }
        return 0;
    }
    char *p=name+strlen(name);
    if (n>=10) *p++='0'+n/10;
    *p++='0'+n%10;
    *p=0;
    return 1;
}

/* 0x84158 -> 0x9d794. The original initializes the returned length to
 * one. An unavailable backend leaves it unchanged, so the wrapper returns
 * success with the caller's buffer untouched. */
int nv_read(NvStore *s,uint16_t key,uint8_t *out,uint32_t size)
{
    char name[40];
    if (!out || !nv_name(key,name)) return NV_INVALID;
    if (!s->ready) return NV_OK;
    void *ctx=s->context;
    uint32_t offset=0,length=0;
    s->lock(ctx,1);
    if (s->lookup(ctx,name,&offset,&length))
        s->read(ctx,offset,out,size<length ? size : length);
    else length=0;
    s->lock(ctx,0);
    return length ? NV_OK : NV_MISSING;
}

/* 0x9d83c. Retiring an existing entry happens in two steps around append. */
int nv_update(NvStore *s,const char *name,const uint8_t *data,uint32_t size)
{
    if (!s->ready) return NV_OFFLINE;
    void *ctx=s->context;
    int result;
    s->lock(ctx,1);
    if (!data) result=s->retire(ctx,name,1);
    else if (s->reserve(ctx,24u+(uint32_t)strlen(name)+size)==-1) result=NV_FULL;
    else {
        uint32_t offset,length;
        int found=s->lookup(ctx,name,&offset,&length);
        result=found ? s->retire(ctx,name,0) : 0;
        if (!result) result=s->append(ctx,name,data,size);
        if (!result && found) result=s->retire(ctx,name,1);
        if (s->collect) s->compact(ctx);
    }
    s->lock(ctx,0);
    return result;
}

/* 0x841cc compares the entire request, including the caller-provided
 * scratch tail after a short read. Never consume uninitialized host bytes. */
int nv_write(NvStore *s,uint16_t key,const uint8_t *data,uint32_t size)
{
    char name[40];
    if (!size || !data) return NV_INVALID;
    if (!s->scratch || size>s->capacity) return NV_BUFFER;
    nv_read(s,key,s->scratch,size);
    if (!memcmp(data,s->scratch,size)) return NV_OK;
    if (!nv_name(key,name)) return NV_INVALID;
    return nv_update(s,name,data,size) ? NV_ASSERT : NV_OK;
}

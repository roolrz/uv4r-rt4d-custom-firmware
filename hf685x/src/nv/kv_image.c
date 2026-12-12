#include "kv_image.h"
#include <string.h>

enum { PAGE=4096, HEADER=16, RECORD=24 };
#define NONE UINT32_MAX
typedef struct { uint32_t base,next; unsigned state,secondary; } Page;
typedef struct { uint32_t pos,size; unsigned state,valid; } Item;

static uint32_t word(const uint8_t *p)
{
    return p[0]+256u*p[1]+65536u*p[2]+16777216u*p[3];
}

static unsigned state(uint8_t flags,unsigned n)
{
    while(n && (flags&(256u>>n))) n--;
    return n;
}

/* 0x9c3b4. Bad strides cannot loop or wrap around the local buffer. */
static Page page(KvImage *m,uint32_t base)
{
    uint8_t *p=m->bytes+base;
    Page s={base,base+PAGE,0,0};
    if(memcmp(p+4,"EF40",4)) return s;
    s.state=state(p[0],3);
    s.secondary=state(p[1],3);
    uint32_t step=word(p+8);
    if(step!=NONE) s.next=step && step<=(m->length-base)/PAGE ? base+step*PAGE : m->length;
    return s;
}

static void boundary(void *ctx,uint32_t base,uint32_t end)
{
    KvImage *m=ctx;
    unsigned empty=4;
    for(unsigned i=0;i<4;i++) {
        if(m->bounds[i].base==base) {
            if(end<=base || end>=base+PAGE) m->bounds[i].base=NONE;
            else m->bounds[i].end=end;
            return;
        }
        if(empty==4 && m->bounds[i].base==NONE) empty=i;
    }
    if(empty<4 && end>base && end<base+PAGE) {
        m->bounds[empty].base=base;
        m->bounds[empty].end=end;
    }
}

static unsigned tag(const char *key)
{
    return ~kv_crc_step(NONE,(const uint8_t *)key,strlen(key))>>16;
}

/* 0x9c41c. Earlier slots age even on a later tag hit. */
static void cache(void *ctx,const char *name,uint32_t pos)
{
    KvImage *m=ctx;
    unsigned t=tag(name),empty=16,old=16,low=65535;
    for(unsigned i=0;i<16;i++) {
        if(m->keys[i].tag==t) {
            m->keys[i].pos=pos;
            if(pos==NONE) m->keys[i].age=0;
            return;
        }
        if(pos==NONE) continue;
        if(m->keys[i].pos==NONE) {
            if(empty==16) empty=i;
        } else {
            if(m->keys[i].age) m->keys[i].age--;
            if(m->keys[i].age<low) { old=i; low=m->keys[i].age; }
        }
    }
    unsigned i=empty<16 ? empty : old;
    if(i<16) {
        m->keys[i].pos=pos;
        m->keys[i].tag=t;
        m->keys[i].age=0;
    }
}

static int program(void *ctx,uint32_t offset,const uint8_t *p,uint32_t n)
{
    KvImage *m=ctx;
    if(offset>m->length || n>m->length-offset) return NV_BUFFER;
    for(uint32_t i=0;i<n;i++) m->bytes[offset+i]&=p[i];
    return NV_OK;
}
static uint8_t flag(void *ctx,uint32_t pos) { return ((KvImage *)ctx)->bytes[pos]; }

/* 0x9c614 / 0x9caa8. First entry is implicit. Resynchronize at KV40
 * after a damaged entry, never parsing a value outside its sector. */
static int next_item(KvImage *m,Page s,Item *e)
{
    uint32_t end=s.base+PAGE;
    uint32_t a=s.base+HEADER;
    if(e->pos!=NONE) {
        a=e->pos+(e->valid ? e->size : 1);
        for(unsigned i=0;i<4;i++)
            if(m->bounds[i].base==s.base && m->bounds[i].end==a) return 0;
        while(a<=end-RECORD && memcmp(m->bytes+a+4,"KV40",4)) a++;
    }
    if(a>end-RECORD) return 0;
    uint8_t *p=m->bytes+a;
    *e=(Item){a,word(p+8),state(*p,5),0};
    if(e->size<RECORD || e->size>end-a) {
        e->size=RECORD;
        e->state=5;
        *p&=0xf7;
    } else if(p[16]<=32 && e->size==RECORD+p[16]+(uint64_t)word(p+20)) {
        e->valid=~kv_crc_step(NONE,p+16,e->size-16)==word(p+12);
    }
    return 1;
}

static uint32_t search(KvImage *m,const char *name)
{
    size_t len=strlen(name);
    for(Page s={0};s.next<m->length;) {
        s=page(m,s.next);
        if(s.state!=2 && s.state!=3) continue;
        Item e={.pos=NONE};
        while(next_item(m,s,&e)) {
            uint8_t *p=m->bytes+e.pos;
            if(e.valid && e.state==2 && p[16]==len && !memcmp(p+RECORD,name,len)) return e.pos;
        }
    }
    return NONE;
}

static uint32_t find(void *ctx,const char *name)
{
    KvImage *m=ctx;
    unsigned t=tag(name);
    size_t n=strlen(name);
    if(n>32) return NONE;
    for(unsigned i=0;i<16;i++) {
        uint32_t a=m->keys[i].pos;
        if(a==NONE || m->keys[i].tag!=t) continue;
        uint8_t *p=m->bytes+a;
        if(p[16]==n && !memcmp(p+RECORD,name,n)) {
            unsigned age=m->keys[i].age;
            m->keys[i].age=age>0xffee ? 65535 : age+16;
            return a;
        }
    }
    uint32_t a=search(m,name);
    if(a!=NONE) cache(m,name,a);
    return a;
}

static uint32_t tail(KvImage *m,Page s)
{
    if(s.state==1) return s.base+HEADER;
    for(unsigned i=0;i<4;i++) if(m->bounds[i].base==s.base) return m->bounds[i].end;
    Item e={.pos=NONE};
    uint32_t end=s.base+HEADER;
    while(next_item(m,s,&e)) {
        if(!e.valid && e.state!=1 && e.state!=5) break;
        if(e.size>s.base+PAGE-end) return s.base+PAGE;
        end+=e.size;
    }
    uint32_t last=s.base+PAGE;
    while(last>end && m->bytes[last-1]==255) last--;
    boundary(m,s.base,last);
    return last;
}

static unsigned count_pages(KvImage *m,unsigned state_id)
{
    unsigned n=0;
    for(Page s={0};s.next<m->length;) {
        s=page(m,s.next);
        n+=s.state==state_id;
    }
    return n;
}

/* 0x9cf30. The spare-sector rule applies to the first allocation pass. */
static uint32_t choose(KvImage *m,KvSector *out,uint32_t n)
{
    unsigned empty=count_pages(m,1);
    for(unsigned pass=2;pass;pass--) {
        if(pass==1) {
            if(!empty) break;
            if(empty==1 && !m->store.collect) {
                m->store.collect=1;
                break;
            }
        }
        for(Page s={0};s.next<m->length;) {
            s=page(m,s.next);
            if(s.state!=pass) continue;
            uint32_t end=tail(m,s),free_bytes=s.base+PAGE-end;
            if(free_bytes<=n || (s.secondary!=1 && (s.secondary!=2 || m->store.collect))) continue;
            out->base=s.base;
            out->end=end;
            out->free_bytes=free_bytes;
            out->state=pass;
            return end;
        }
    }
    return NONE;
}

/* 0x9d3d0. Migration uses the inner allocator, so it cannot recursively
 * collect. The first four bytes are replaced by new state bits. */
static int move_item(KvImage *m,Item e,const char *key)
{
    KvSector dst=m->sector;
    if(e.state==2) kv_retire(&m->sector,key,e.pos,0);
    uint32_t at=choose(m,&dst,e.size);
    if(at==NONE) { m->failed_moves++; return NV_FULL; }
    if(!m->recovering || search(m,key)==NONE) {
        uint8_t *d=m->bytes+at;
        if(dst.state==1) m->bytes[dst.base]&=0xbf;
        if(dst.state==2 && dst.free_bytes-e.size<=55) {
            m->bytes[dst.base]&=0xdf;
            boundary(m,dst.base,dst.base+PAGE);
        }
        d[0]&=0x7f;
        for(uint32_t i=4;i<e.size;i+=32) {
            unsigned n=e.size-i>32 ? 32 : e.size-i;
            program(m,at+i,m->bytes+e.pos+i,n);
        }
        d[0]&=0xbf;
        boundary(m,dst.base,at+e.size);
        cache(m,key,at);
    }
    kv_retire(&m->sector,key,e.pos,1);
    return NV_OK;
}

static void initialize(KvImage *m,uint32_t base)
{
    uint8_t *p=m->bytes+base;
    memset(p,255,PAGE);
    p[0]=p[1]=127;
    memcpy(p+4,"EF40",4);
    boundary(m,base,base+PAGE);
}

/* 0x9d00c / 0x9d6c0 / 0x9d5f0. The original does not propagate a move
 * failure before reinitializing the source. Count it for offline diagnosis. */
void kv_image_collect(KvImage *m)
{
    if(count_pages(m,1)<=1) for(Page s={0};s.next<m->length;) {
        s=page(m,s.next);
        if(s.secondary!=2 && s.secondary!=3) continue;
        uint8_t *p=m->bytes+s.base;
        p[1]&=0xdf;
        Item e={.pos=NONE};
        while(s.state!=1 && next_item(m,s,&e)) {
            if(!e.valid) kv_retire(&m->sector,"",e.pos,1);
            else if(e.state==2 || e.state==3) {
                char name[33]={0};
                memcpy(name,m->bytes+e.pos+RECORD,m->bytes[e.pos+16]);
                move_item(m,e,name);
            }
        }
        initialize(m,s.base);
    }
    m->sector.collect=m->store.collect=0;
}

uint32_t kv_image_reserve(KvImage *m,uint32_t size)
{
    uint32_t a=choose(m,&m->sector,size);
    if(a==NONE && m->store.collect==1) {
        kv_image_collect(m);
        a=choose(m,&m->sector,size);
    }
    if(a==NONE) m->store.collect=0;
    return a;
}

static int lookup(void *ctx,const char *key,uint32_t *offset,uint32_t *length)
{
    KvImage *m=ctx;
    uint32_t a=find(ctx,key);
    if(a==NONE) return 0;
    m->old=a;
    *offset=a+RECORD+m->bytes[a+16];
    *length=word(m->bytes+a+20);
    return *offset<=m->length && *length<=m->length-*offset;
}
static int reserve(void *ctx,uint32_t size) { return kv_image_reserve(ctx,size)==NONE ? -1 : 0; }
static void read_value(void *ctx,uint32_t pos,uint8_t *p,uint32_t n)
{
    memcpy(p,((KvImage *)ctx)->bytes+pos,n);
}
static int append(void *ctx,const char *name,const uint8_t *value,uint32_t n)
{
    KvImage *m=ctx;
    int rc=kv_append(&m->sector,name,value,n);
    if(m->sector.collect) m->store.collect=1;
    return rc;
}
static int retire(void *ctx,const char *name,int final)
{
    KvImage *m=ctx;
    return kv_retire(&m->sector,name,final && !m->sector.replacing ? NONE : m->old,final);
}
static int recover(void *ctx) { return kv_image_recover(ctx,NULL,0); }
static void compact(void *ctx) { kv_image_collect(ctx); }
static void lock(void *ctx,int enter) { (void)ctx; (void)enter; }

int kv_image_open(KvImage *m,uint8_t *p,size_t size,uint8_t *scratch,size_t capacity)
{
    if(!m || !p || size<2*PAGE || size>UINT32_MAX || size%PAGE) return NV_INVALID;
    *m=(KvImage){.bytes=p,.length=size,.old=NONE};
    memset(m->bounds,255,sizeof m->bounds);
    memset(m->keys,255,sizeof m->keys);
    m->sector=(KvSector){.context=m,.write=program,.read_flag=flag,.boundary=boundary,
        .cache=cache,.find=find};
    m->store=(NvStore){.context=m,.ready=1,.lock=lock,.lookup=lookup,.read=read_value,
        .reserve=reserve,.append=append,.retire=retire,.compact=compact,.recover=recover,
        .scratch=scratch,.capacity=capacity};
    return NV_OK;
}

/* 0x9d55c. An interrupted write is discarded. A replacement in progress
 * is copied only if there is no committed record with the same name. */
static int recover_records(KvImage *m)
{
    for(Page s={0};s.next<m->length;) {
        s=page(m,s.next);
        if(s.state!=2 && s.state!=3) continue;
        Item e={.pos=NONE};
        while(next_item(m,s,&e)) {
            if(e.valid && e.state==3) {
                char name[33]={0};
                memcpy(name,m->bytes+e.pos+RECORD,m->bytes[e.pos+16]);
                if(move_item(m,e,name)) return NV_FULL;
            } else if(e.state==1) {
                m->bytes[e.pos]&=0xf7;
                return NV_OK;
            } else if(!e.valid) kv_retire(&m->sector,"",e.pos,1);
        }
    }
    return NV_OK;
}

/* 0x9db20 -> 0x9da44. Explicit operation on a private copy, separate
 * from opening an image. Limit retries for irrecoverable synthetic inputs. */
int kv_image_recover(KvImage *m,const KvDefault *defaults,size_t count)
{
    if(!m || !m->bytes || (!defaults && count)) return NV_INVALID;
    for(size_t i=0;i<count;i++)
        if(!defaults[i].key || !defaults[i].value) return NV_INVALID;
    memset(m->bounds,255,sizeof m->bounds);
    memset(m->keys,255,sizeof m->keys);
    m->recovering=1;
    m->sector.replacing=m->sector.collect=m->store.collect=0;
    m->store.ready=0;
    unsigned repaired=0;
    for(Page s={0};s.next<m->length;) {
        s=page(m,s.next);
        if(memcmp(m->bytes+s.base+4,"EF40",4)) {
            initialize(m,s.base);
            repaired++;
        }
    }
    int rc=NV_OK;
    if(repaired==m->length/PAGE) {
        if(!count) { rc=NV_INVALID; goto done; }
        for(uint32_t a=0;a<m->length;a+=PAGE) initialize(m,a);
        for(size_t i=0;i<count;i++) {
            const KvDefault *d=defaults+i;
            size_t n=d->length ? d->length : strlen((const char *)d->value);
            size_t k=strlen(d->key);
            if(k>32 || n>PAGE-HEADER-RECORD-k) continue;
            if(kv_image_reserve(m,RECORD+k+n)!=NONE)
                append(m,d->key,d->value,n);
        }
    }
    for(Page s={0};s.next<m->length;) {
        s=page(m,s.next);
        if(s.secondary==3) {
            m->store.collect=1;
            kv_image_collect(m);
        }
    }
    for(unsigned attempt=0;;attempt++) {
        rc=recover_records(m);
        if(!m->store.collect) break;
        if(attempt>=m->length/PAGE) { rc=NV_FULL; break; }
        kv_image_collect(m);
    }
done:
    m->recovering=0;
    m->store.ready=rc==NV_OK;
    return rc;
}

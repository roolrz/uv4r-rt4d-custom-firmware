/* Fixed-address KV40 environment reader. All storage operations are
 * emulated in the test harness. Only the original image supplies tables. */
#include <stdint.h>
#include <stddef.h>

typedef uint32_t Word;
typedef struct {
    uint8_t state,valid,name_len,pad;
    Word reserved,size,value_len;
    char name[32];
    Word start,value;
} Entry;
typedef struct {
    uint8_t flags[4];
    Word magic,size,crc;
    uint8_t name_len,pad[3];
    Word value_len;
} Header;
typedef struct { uint16_t tag,age; Word addr; } Cache;
typedef struct { Word base,end; } Boundary;
_Static_assert(sizeof(Header)==24 && offsetof(Entry,start)==48 && sizeof(Entry)==56,"KV40 ABI");
#define MAX_LEN (*(volatile Word *)0x400414)
#define READY (*(volatile uint8_t *)0x4209fe)
#define CACHE ((Cache *)0x420978)
#define BOUNDS ((const Boundary *)0x420a18)
#define NONE UINT32_MAX

extern int env_read(Word,void *,unsigned);
extern void env_mark(Word,void *,unsigned,unsigned);
extern void env_large(unsigned,Entry *,int);
extern int env_lookup(const char *,Entry *);
extern void env_lock(void);
extern void env_unlock(void);
extern void env_log(const char *);
extern void env_bad_crc(const char *,Word);

Word env_crc(Word crc,const uint8_t *p,unsigned n)
{
    const Word *table=(const Word *)0x15a6fc;
    crc=~crc;
    while (n--) crc=(crc>>8)^table[(crc^*p++)&255];
    return ~crc;
}

/* Highest cleared bit, counted from the MSB, using states 0..count-1. */
unsigned env_state(const uint8_t *flags,unsigned count)
{
    unsigned n=count-1;
    while (n && (flags[(n-1)/8] & (128u>>((n-1)%8)))) n--;
    return n;
}

void env_cache(const uint8_t *key,unsigned count,Word addr)
{
    unsigned tag=env_crc(0,key,count)>>16;
    unsigned empty=16,old=16,lowest=65535;
    for (unsigned i=0;i<16;i++) {
        Cache *e=CACHE+i;
        if (e->tag==tag) {
            e->addr=addr;
            if (addr==NONE) e->age=0;
            return;
        }
        if (addr==NONE) continue;
        if (e->addr==NONE) {
            if (empty==16) empty=i;
        } else {
            if (e->age) e->age--;
            if (e->age<lowest) {
                lowest=e->age;
                old=i;
            }
        }
    }
    unsigned slot=empty!=16 ? empty : old;
    if (slot!=16) CACHE[slot]=(Cache){tag,0,addr};
}

typedef struct {
    uint8_t valid,state,secondary,pad;
    Word base,magic,stride,free_space,end;
} Sector;
_Static_assert(sizeof(Sector)==24,"sector layout");

Word env_next(const Sector *sector,const Entry *e)
{
    Word base=sector->base, pos=e->start;
    if (pos==NONE) return base+16;
    if (pos>base+4096) return NONE;
    pos+=e->valid ? e->size : 1;
#pragma GCC unroll 1
    for (unsigned i=0;i<4;i++) {
        if (BOUNDS[i].base==(pos&~4095u)) {
            if (BOUNDS[i].end==pos) return NONE;
            break;
        }
    }
    /* A 32-byte read covers 28 candidate positions. The magic follows
     * four flag bytes. Starts before the requested position are ignored. */
    for (Word at=pos;at<base+4080;at+=28) {
        uint8_t bytes[32];
        env_read(at,bytes,32);
        Word tag=0;
        for (unsigned j=0;j<31 && at+j<base+4083;j++) {
            tag=(tag>>8) | ((Word)bytes[j]<<24);
            Word candidate=at+j-7;
            if (candidate>=pos && tag==0x3034564b)
                return e->size ? candidate : NONE;
        }
    }
    return NONE;
}

int env_entry(Entry *e)
{
    Header h;
    env_read(e->start,&h,sizeof h);
    e->state=env_state(h.flags,6);
    Word size=e->size=h.size;
    Word limit=MAX_LEN;
    if (size==NONE || size<16 || size>limit) {
        e->size=sizeof h;
        if (e->state!=5) {
            e->state=5;
            env_mark(e->start,&h,6,5);
        }
    } else if (size>4080 && size<limit) {
        env_large(0,e,1);
        return 2;
    } else {
        Word crc=0;
        for (Word done=16;done<size;) {
            uint8_t chunk[32];
            Word n=size-done;
            if (n>32) n=32;
            env_read(e->start+done,chunk,n);
            crc=env_crc(crc,chunk,n);
            done+=n;
        }
        if (crc==h.crc && h.name_len<=sizeof e->name) {
            e->valid=1;
            env_read(e->start+sizeof h,e->name,h.name_len);
            e->value=e->start+sizeof h+h.name_len;
            e->value_len=h.value_len;
            e->name_len=h.name_len;
            return 0;
        }
    }
    e->valid=0;
    return 2;
}

unsigned read_setting(const char *key,void *dst,unsigned capacity,unsigned *actual)
{
    if (!READY) {
        env_log((const char *)0x15a675);
        return 0;
    }
    Entry entry;
    unsigned n=0;
    env_lock();
    if (env_lookup(key,&entry)) {
        if (actual) *actual=entry.value_len;
        n=capacity<entry.value_len ? capacity : entry.value_len;
        if (dst) env_read(entry.value,dst,n);
    } else if (actual) *actual=0;
    env_unlock();
    return n;
}

#define FIRST_SECTOR (*(volatile Word *)0x4209f8)
extern unsigned env_strlen(const char *);
extern int compare_names(const char *,const char *,unsigned);
extern void env_update_end(Word,Word);

Word env_sector_next(const Sector *sector)
{
    if (sector->base==NONE) return FIRST_SECTOR;
    Word step=sector->stride==NONE ? 1 : sector->stride;
    Word next=sector->base+step*4096;
    return next>=FIRST_SECTOR+MAX_LEN ? NONE : next;
}

int env_match(Entry *e,const char *key,uint8_t *found)
{
    unsigned length=env_strlen(key);
    if (!e->valid || length!=e->name_len || e->state!=2 ||
        compare_names(e->name,key,length)) return 0;
    *found=1;
    return 1;
}

int env_sector(Word base,Sector *s,unsigned scan)
{
    Word header[4];
    if (!s || (base&4095)) return 7;
    env_read(base,header,16);
    s->base=base;
    s->magic=header[1];
    if (s->magic!=0x30344645) {
        s->valid=0;
        s->stride=NONE;
        return 7;
    }
    s->valid=1;
    s->stride=header[2];
    s->state=env_state((const uint8_t *)header,4);
    s->secondary=env_state((const uint8_t *)header+1,4);
    if (!scan) return 0;
    s->end=base+16;
    s->free_space=s->state==1 ? 4080 : 0;
    if (s->state!=2) return 0;
#pragma GCC unroll 1
    for (unsigned i=0;i<4;i++) if (BOUNDS[i].base==base) {
        s->end=BOUNDS[i].end;
        s->free_space=base+4096-s->end;
        return 0;
    }
    Entry e;
    e.start=NONE;
    s->free_space=4080;
    int result=0;
    while ((e.start=env_next(s,&e))!=NONE) {
        env_entry(&e);
        if (!e.valid && (e.state&~4)!=1) {
            result=2;
            env_bad_crc((const char *)0x15a6cc,e.start);
            s->free_space=0;
            break;
        }
        s->end+=e.size;
        s->free_space-=e.size;
    }
    /* Preserve the trailing erased run even when a partial write follows
     * the last intact record. */
    Word limit=base+4096,last=s->end;
    int erased=0;
    for (Word addr=s->end;addr<limit;addr+=32) {
        uint8_t bytes[32];
        Word n=limit-addr<32 ? limit-addr : 32;
        env_read(addr,bytes,n);
        for (Word i=0;i<n;i++) {
            if (bytes[i]==255 && !erased) last=addr+i;
            erased=bytes[i]==255;
        }
    }
    if (erased) limit=last;
    if (s->end!=limit) {
        s->end=limit;
        s->free_space=base+4096-limit;
    }
    env_update_end(s->base,s->end);
    return result;
}

typedef int (*Visit)(Entry *,const char *,uint8_t *);
void env_visit(Entry *e,const char *key,uint8_t *found,Visit callback)
{
    Sector s;
    s.base=NONE;
    Word addr;
    while ((addr=env_sector_next(&s))!=NONE) {
        if (env_sector(addr,&s,0) || !callback || (s.state!=2 && s.state!=3)) continue;
        e->start=NONE;
        while ((e->start=env_next(&s,e))!=NONE) {
            env_entry(e);
            if (callback(e,key,found)) return;
        }
    }
}

int env_lookup(const char *key,Entry *e)
{
    unsigned n=env_strlen(key);
    if (n>sizeof e->name) return 0;
    unsigned tag=env_crc(0,(const uint8_t *)key,n)>>16;
    for (Cache *slot=CACHE;slot!=CACHE+16;slot++) {
        if (slot->addr==NONE || slot->tag!=tag) continue;
        char name[32];
        env_read(slot->addr+24,name,sizeof name);
        if (compare_names(key,name,n)) continue;
        e->start=slot->addr;
        slot->age=slot->age>0xffee ? 0xffff : slot->age+16;
        /* Require a valid record before using its value offset. */
        env_entry(e);
        return e->valid;
    }
    uint8_t found=0;
    env_visit(e,key,&found,env_match);
    if (found) env_cache((const uint8_t *)key,n,e->start);
    return found;
}


void env_update_end(Word base,Word end)
{
    Boundary *slots=(Boundary *)0x420a18;
    Boundary *empty=0;
#pragma GCC unroll 1
    for (int i=0;i<4;i++) {
        if (base==slots[i].base) {
            if (end<=base || end>=base+4096) slots[i].base=NONE;
            else slots[i].end=end;
            return;
        }
        if (!empty && slots[i].base==NONE) empty=slots+i;
    }
    if (end>base && end<base+4096 && empty) *empty=(Boundary){base,end};
}

extern int read_flash(void *,unsigned,unsigned);
int env_read(Word offset,void *dst,unsigned length)
{
    read_flash(dst,length,offset);
    return 0;
}

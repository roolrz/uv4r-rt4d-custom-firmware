/* Exercise actual session -> profile -> NV calls without a physical backend. */
#include "session.h"
#include "radio_controls.h"
#include "kv_image.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t config[CONFIG_SIZE],cal[1205],scratch[1072],disk[4*4096];
static uint32_t current,old;
static KvImage image;
static void (*read_impl)(void *,uint32_t,uint8_t *,uint32_t);
static int (*append_impl)(void *,const char *,const uint8_t *,uint32_t);
enum { HEADER=24+sizeof("CHANNELG_1")-1, RECORD=HEADER+sizeof scratch };
static unsigned locks,reads,writes,replies,expected;
static void lock(void *ctx,int acquire)
{
    (void)ctx;
    assert(locks==(unsigned)!acquire);
    locks=acquire;
}
static void read_item(void *ctx,uint32_t offset,uint8_t *p,uint32_t length)
{
    assert(locks && length==sizeof scratch);
    reads++;
    read_impl(ctx,offset,p,length);
}
static int append(void *ctx,const char *name,const uint8_t *p,uint32_t n)
{
    assert(locks && !strcmp(name,"CHANNELG_1") && n==sizeof scratch);
    int rc=append_impl(ctx,name,p,n);
    if(!rc) {
        old=current;
        current=image.sector.end;
        writes++;
    }
    return rc;
}
static uint32_t service(uint32_t fn,uint32_t a,uint32_t b,uint32_t c,uint32_t d)
{
    (void)a; (void)b; (void)c; (void)d;
    assert(fn==0xa03e8 || fn==0x7fbe4 || fn==0x7f938 || fn==0x46fa8 || fn==0x4ad64 || fn==0x5c68c || fn==DISCARD_MESSAGE);
    return 0;
}
static void post(const uint8_t *p,unsigned n)
{
    if(n==14 && p[6]==0xd5 && p[7]==4) return;
    assert(!locks && n==13 && p[6]+256u*p[7]==expected && p[10]==1);
    if (!replies) assert(writes==1 && !reads);
    replies++;
}
static void put32(uint8_t *p,uint32_t v)
{
    for(unsigned i=0;i<4;i++) p[i]=v>>(i*8);
}
static RadioControls radio;
static unsigned queued,reg_writes;
static uint32_t bus(uint32_t pc,uint32_t a,uint32_t b,uint32_t c,uint32_t d)
{
    (void)a; (void)b; (void)c; (void)d;
    if(pc==0x47e00) reg_writes++;
    else assert(pc==0x9edb8 || pc==0x9ef18 || pc==0x48740);
    return 0;
}
static uint32_t boot_service(uint32_t pc,uint32_t a,uint32_t b,uint32_t c,uint32_t d)
{
    (void)c; (void)d;
    if(!radio_control(&radio,bus,pc,a,b))
        assert(pc==0x483f8 || pc==0x5a3c0 || pc==0x47d80);
    return 0;
}
static void boot_post(const uint8_t *p,unsigned n)
{
    static const unsigned ids[]={0x1284,0x5fc,0x660,0x624,0x1100};
    assert(queued<5 && n>=12 && n==12u+p[8] && p[6]+256u*p[7]==ids[queued]);
    queued++;
}
static void boot_channel(Codeplug *book,ChannelProfile *profile)
{
    Router r={.service=boot_service};
    Session s={.router=&r,.state=1,.stored_channel=17,.book=book,.profile=profile,.post=boot_post};
    r.session=&s;
    uint8_t *p=config+CHANNEL_BASE+17*CHANNEL_SIZE;
    p[37]=1; config[6064]=config[6065]=1; config[6064+18]=9;
    config[CONTACT_BASE]=9; config[CONTACT_BASE+1]=2;
    put32(config+CONTACT_BASE+18,123456);
    cal[15]=cal[17]=2;
    for(unsigned reverse=0;reverse<2;reverse++) {
        p[7]=reverse?2:0;
        queued=reg_writes=0;
        session_start_channel(&s);
        assert(s.profile_result && s.active==17 && s.low_band && s.startup_phase==3);
        assert(r.status==3 && queued==5 && reg_writes==11);
        assert(radio.started && radio.digital && radio.width==3);
        assert(radio.rx==100000000 && radio.tx==(reverse?100000000:110000000));
        if(!reverse) assert(s.group_count==1 && s.group_ids[0]==123456);
        else assert(!s.group_count && !s.group_ids[0]);
        p[37]=0;
    }
    puts("Boot -> channel profile -> group refresh -> RF shadow and five queued messages OK");
}
int main(void)
{
    memset(disk,255,sizeof disk);
    for(unsigned i=0;i<sizeof disk;i+=4096) {
        disk[i]=disk[i+1]=127;
        memcpy(disk+i+4,"EF40",4);
    }
    assert(kv_image_open(&image,disk,sizeof disk,scratch,sizeof scratch)==NV_OK);
    read_impl=image.store.read;
    append_impl=image.store.append;
    image.store.read=read_item;
    image.store.append=append;
    image.store.lock=lock;
    Codeplug book={.config=config,.size=CONFIG_SIZE};
    ChannelProfile profile={.lower={cal,sizeof cal}};
    uint8_t request[14]={0,3,0,4,2,0,0x1b,0x11,2,0,1,255,255,255};
    Router r={.service=service,.status=3,.message=request,.available=sizeof request};
    Session s={.router=&r,.store=&image.store,.book=&book,.editable=config,
               .active=17,.profile=&profile,.post=post};
    r.session=&s;
    uint8_t *p=config+CHANNEL_BASE+17*CHANNEL_SIZE;
    p[0]=18; p[2]=1; p[5]=1;
    put32(p+16,110000000);
    put32(p+20,100000000);
    cal[18]=cal[1112]=2;
    for(unsigned i=0;i<2;i++) {
        unsigned f=100000000+i*10000000;
        put32(cal+20+84*i,f);
        put32(cal+24+84*i,f);
        put32(cal+1114+4*i,f);
        cal[28+84*i]=42+i;
        cal[30+84*i]=77+i;
        cal[102+84*i]=92+i;
    }
    expected=0x111c;
    route_worker(&r,SP,0x111b,0x500000,2,0x111b,sizeof request);
    assert(s.profile_result==1 && s.storage_result==NV_OK && r.status==1);
    assert(s.power_table[0]==77 && s.power_table[1]==42 && s.power_table[2]==92);
    assert(!locks && writes==1 && reads==1 && replies==1 && p[7]==2);
    assert(!memcmp(disk+current+HEADER,config+CHANNEL_BASE-16+1072,sizeof scratch));
    expected=0x1113;
    request[6]=0x12; request[11]=2;
    route_worker(&r,SP,0x1112,0x500000,2,0x1112,sizeof request);
    assert(writes==2 && reads==2 && replies==2 && p[8]==2 && s.power_value==92);
    route_worker(&r,SP,0x1112,0x500000,2,0x1112,sizeof request);
    assert(!locks && writes==2 && reads==2 && replies==3);
    assert(!memcmp(disk+current+HEADER,config+CHANNEL_BASE-16+1072,sizeof scratch));
    assert(old==16 && current==16+RECORD && image.bounds[0].end==16+2*RECORD);
    assert(disk[old]==0x0f && disk[current]==0x3f && disk[1]==0x3f);
    assert(!memcmp(disk+current+4,"KV40",4));
    assert(!memcmp(disk+current+24,"CHANNELG_1",HEADER-24));
    assert(!image.sector.replacing && !image.store.collect);
    for(unsigned i=0;i<64;i++) {
        request[11]=i%3;
        route_worker(&r,SP,0x1112,0x500000,2,0x1112,sizeof request);
        assert(s.storage_result==NV_OK && !locks && writes==3+i && p[8]==i%3);
    }
    assert(!image.failed_moves);
    /* Discard every cache and recover the persisted channel block. */
    assert(kv_image_open(&image,disk,sizeof disk,scratch,sizeof scratch)==NV_OK);
    request[6]=0x3c; request[7]=0x11;
    s.storage_result=NV_OFFLINE;
    image.store.lock=lock;
    route_worker(&r,SP,0x113c,0x500000,2,0x113c,sizeof request);
    assert(s.storage_result==NV_OK && !locks);
    assert(nv_read(&image.store,547,scratch,sizeof scratch)==NV_OK);
    assert(!memcmp(scratch,config+CHANNEL_BASE-16+1072,sizeof scratch));
    boot_channel(&book,&profile);
    puts("Session -> channel profile -> NV -> KV40 replacement and duplicate suppression OK");
}

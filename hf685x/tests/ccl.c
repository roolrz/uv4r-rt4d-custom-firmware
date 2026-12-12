#include "machine.h"
#include "ccl.h"
#include "msgproc.h"
#include "session.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BASE=0x422030, PACKET=0x500000, POOL=0x510000, STACK=0x600000, END=0x8000 };
#ifdef ARM_ORACLE
#include "at_arm.h"
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
#else
static uint8_t ram[0x700000];
#define CHECK(x) do { if(!(x)){fprintf(stderr,"op %x event %x phase %u trial %u pc %x line %d %s\n",kind,event,phase,trial,cpu.pc,__LINE__,#x);exit(1);} } while(0)
#endif
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static U packet_size=64;
static U kind,trial,count,seen,allocated,event,phase,cases;
enum { WORKER=0x3b248 };
static struct Effect { U fn,a,b,c; uint8_t bytes[1056]; } logbook[64];
static U record(U fn,U a,U b,U c,U d)
{
    (void)d;
    CHECK(count<64);
    logbook[count++]=(struct Effect){fn,a,b,c,{0}};
    return 0;
}
static void post(const uint8_t *p,unsigned n)
{
    CHECK(n<=1056);
    record(0x7eb60,p[6]+256u*p[7],0,n,0);
    memcpy(logbook[count-1].bytes,p,n);
}
static void compare(U fn,U a,U b,U c)
{
    CHECK(seen<count);
    struct Effect *e=logbook+seen++;
#ifndef ARM_ORACLE
    if(e->fn!=fn) fprintf(stderr,"expected %x actual %x at %u\n",e->fn,fn,seen);
#endif
    CHECK(e->fn==fn);
    if(fn==0x7eb60) {
        CHECK(b==POOL && c==allocated && c==e->c && a==e->a);
        /* Keep the C output intact. Exclude uninitialized stack tails only. */
        unsigned used=a==0x10b ? (ram[PACKET+10]==1?22:52) : c;
        CHECK(used<=c);
        for(unsigned i=0;i<used;i++) {
            if((a==0x105 && i==12) || (a==0x108 && i==14) ||
               (a==0x101 && (i==20 || i==21))) continue;
            unsigned difference=e->bytes[i]^ram[b+i];
            if(a==0x100 && i==21) difference&=~32u;
#ifndef ARM_ORACLE
            if(difference) fprintf(stderr,"id %x byte %u C %x ARM %x\n",a,i,e->bytes[i],ram[b+i]);
#endif
            CHECK(!difference);
        }
    } else if(fn==0x7f7b4) CHECK(a==e->a && b==e->b && c==e->c);
    else if(fn==0x7f938) CHECK(a==e->a && b==e->b);

    else if(fn!=0x9e464 && fn!=0xa1834) CHECK(a==e->a);
}
U arm_service_a09fc(U n) { CHECK(n<=1056); memset(ram+POOL,0,n); allocated=n; return POOL; }
#ifdef ARM_ORACLE
#define SERVICE(addr) U arm_service_##addr(U a,U b,U c) { cpu.pc=0x##addr; compare(cpu.pc,a,b,c); return 0; }
U arm_service_40678(void) { return 0; }
SERVICE(9e464) SERVICE(af154) SERVICE(af170)
SERVICE(7fa9c) SERVICE(a0a6c)
SERVICE(7f7b4) SERVICE(7f938) SERVICE(7eb60)
SERVICE(a1834)
SERVICE(9e4dc)
#endif

static void run(void)
{
#ifdef ARM_ORACLE
    if(kind==WORKER) ((void (*)(U,U,U))kind)(event,PACKET,packet_size);
    else ((void (*)(U))kind)(PACKET);
#else
    U *v=cpu.r;
    v[0]=PACKET; v[13]=STACK; v[14]=END; cpu.pc=kind;
    if(kind==WORKER) { v[0]=event; v[1]=PACKET; v[2]=packet_size; }
    for(unsigned i=0;cpu.pc!=END;i++) {
        U pc=cpu.pc;
        CHECK(i<100000 && !cpu.stop);
        switch(pc) {
        case 0xa09fc: v[0]=arm_service_a09fc(v[0]); break;
        case 0xae76c: CHECK(v[2]<=1024); memset(ram+v[0],v[1],v[2]); break;
        case 0xae510: CHECK(v[2]<=1024); memcpy(ram+v[0],ram+v[1],v[2]); break;
        case 0x27ff8: CHECK(v[1]); { U b=v[1]; v[1]=v[0]%b; v[0]/=b; } break;
        case 0x27ed0: CHECK(v[1]); v[0]/=v[1]; break;
        case 0x40678: v[0]=0; break;
        case 0x9e464: case 0xaf154: case 0xaf170:
        case 0x7fa9c: case 0xa0a6c:
        case 0x7f7b4: case 0x7f938: case 0x7eb60:
          case 0xa1834:
           case 0x9e4dc:
            compare(pc,v[0],v[1],v[2]); v[0]=0; break;
        default: execute_one(&cpu); continue;
        }
        cpu.pc=v[14];
    }
    CHECK(v[13]==STACK);
#endif
    CHECK(seen==count);
}
static void exercise(void)
{
    uint8_t p[320];
    Ccl c={.post=post};
    Router r={.ccl=&c,.service=record,.ccl_thread=0x1234,.ccl_period=500};
    CclState *s=&c.state;
    count=seen=allocated=0;
    memset(s,0x5a,sizeof *s);
    r.phase=s->phase=1+trial%5;
    s->op=trial/5%15; s->kind=trial/3%3; s->confirmed=trial%2;
    s->direction=trial/7%3; s->closing=trial%3; s->active=trial/29%2;
    s->step=trial%29==28 ? 255 : trial%29;
    s->remaining=trial%4; s->headers=trial%4; s->blocks=trial%4;
    s->width=12; s->cursor=trial%4*12; s->format=7;
    s->call_option=trial/7%2;
    s->response=trial%2;
    s->mode=(uint8_t[]){0,1,2,3,13,14,15,8}[trial/3%8];
    if(s->step==3) s->op=5+trial/8%3;
    if(kind==0x3939c && s->op!=1 && s->op!=2 && s->op!=3 &&
       s->op!=10 && s->op!=5 && s->op!=6 && s->op!=7) s->op=5;
    ram[0x417654]=c.field_54=trial;
    ram[0x4176a4]=c.field_a4=trial;
    ram[0x4176a5]=c.field_a5=trial%8;
    s->release_period=500; s->size=trial%2 ? 37 : 39;
    s->preambles=trial/3%4; s->extended=trial%2;
    s->retries=s->attempts=trial%3; s->pending=s->abort_pending=trial%2;
    s->timer9=r.ccl_timer[0]=trial%2;
    s->timer1=s->timer0=s->timer_ack=s->timer14=s->timer2=0;
    for(unsigned i=0;i<sizeof p;i++) p[i]=i*31+trial;
    p[10]=trial%19; p[12]=trial%15; p[13]=0;
    p[18]=trial%15; p[19]=trial/15%3; p[22]=trial/45%2; p[24]=trial/4%2;
    p[30]=(uint8_t[]){7,8,10}[trial/90%3]; p[33]=trial/2; p[34]=0;
    if(kind==0x39194) p[24]=trial%6;
    if(kind==0x394b0 && trial%3==0) s->op=p[18];
    if(kind==0x38384 && trial>=1024) {
        s->active=0; p[18]=2+trial%2; p[19]=1;
        p[22]=trial/512%2; p[30]=(uint8_t[]){7,8,10}[(trial-1024)/1024];
        p[33]=trial/2;
    }
    if(kind==0x392d0 || kind==0x395d0 || kind==0x39d48) {
        p[10]=trial%7 ? trial%5 : 255;
        s->flag4ba=trial/9%2;
    }
    if(kind==0x38924 || kind==0x38a78 || kind==0x39a70 || kind==0x390f8 || kind==0x39074 || kind>=0x3a1e0) {
        p[8]=0; p[9]=20; p[10]=trial%17==1; p[11]=trial%19==2?17:1;
        s->cfg46b=trial%7!=3;
        ram[0x41765d]=c.promiscuous=trial%2;
        p[18]=trial%2?3:0; p[19]=trial%3?16:144;
        if(kind==0x38a78 || kind==0x39a70) {
            p[18]=(uint8_t[]){0,1,2,3,13,14}[trial%6]+64*(trial/6%4);
            p[19]=trial; s->op=1+trial/24%4;
            p[27]=trial%5==1?8:trial/2;
        }
    }
    if(kind==0x3a1e0 || kind==0x3a32c) {
        s->received_slot=p[27]; s->option=p[20]>>7;
        s->call_option=p[19]==16 && (p[20]&64); s->mismatches=trial%6;
        s->destination=p[21]*65536+p[22]*256+p[23]+(trial%3==0);
        s->source=p[24]*65536+p[25]*256+p[26]+(trial%5==0);
        if(kind==0x3a32c && trial%3) {
            p[18]=4+trial%5;
            s->work[0]=2; s->work[4]=trial/8%4;
        }
    }
    ram[0x411bfd]=c.parts=2+trial%3;
    ram[0x411bfe]=c.part=trial/5%3;
    if(kind==0x3a61c || kind==0x3a898) {
        p[9]=22; p[19]=trial%13==1?144:0;
        s->op=1+trial/2%4; s->slot=p[27]+(trial%9==0);
        s->expected_blocks=3; s->width=12;
        s->offset=s->size=kind==0x3a61c ? 24 : 36;
        if(trial%7==1) s->offset-=12;
        s->crc_ok=trial%13==0;
        memset(s->data,0,36); memset(p+20,0,12); s->slot=trial%9==0;
        if(trial%3==1) s->data[30]=191;
        if(trial%5==0) s->data[0]=9;
        if(trial%4==2) p[20]=1;
    }
    if(kind==0x38cc0 || kind==0x38f2c || kind==0x39728) {
        s->timer1=r.ccl_timer[1]=trial%2;
        s->cfg46b=1; s->op=trial/12%14; s->cfg4c2=trial/15%4;
        p[10]=trial%29==1; p[11]=trial%11==0?2:1;
        p[18]=(uint8_t[]){4,5,7,18,29,31,32,36,38,39,61,12}[trial%12];
        p[19]=trial/7%2?16:0;
        p[21]=(uint8_t[]){0,126,127,128,254,255,72}[trial/12%7];
        if(p[18]==7) { s->extended=4; p[11]=15; }
        if(trial%5) {
            s->destination=p[25]*65536+p[26]*256+p[27];
            s->source=p[22]*65536+p[23]*256+p[24];
            if(p[18]==38) { U t=s->destination; s->destination=s->source; s->source=t; }
        }
    }
    if(kind==0x36df0) {
        p[10]=1+trial%2; p[12]=trial/2%4; p[13]=trial/8%32;
    }
    if(kind==WORKER) {
        r.phase=s->phase=phase;
        r.available=64; r.message=p;
        p[4]=event>=0x5fa || event==0x4d5 || event==0x4d8 ? 2 : 1;
        p[5]=0; p[6]=event; p[7]=event>>8;
        p[10]=trial%4; p[11]=0; p[12]=trial%4;
        p[33]=trial%20;
        memcpy(r.saved,s->saved,16);
        s->timer1=s->timer0=s->timer_ack=s->timer14=s->timer2=trial%2;
        for(unsigned i=1;i<6;i++) r.ccl_timer[i]=trial%2;
        if(event>=0x110 && event<=0x11a && event!=0x119) {
            p[8]=22; p[9]=0; p[10]=1; p[11]=trial%3==0;
            s->cfg46b=1; s->offset=0;
            p[19]=event==0x112 ? 4 : 3;
            ram[0x41765d]=c.promiscuous=trial%2;
        }
    }
    memcpy(ram+BASE,s,sizeof *s);
    memcpy(ram+PACKET,p,sizeof p);
    write_mem(&cpu,0x42eb08,r.ccl_thread,4);
    cases++;
    if(kind==WORKER) {
        route_worker(&r,CCL,event,PACKET,p[4],event,64);
        CHECK(!c.invalid);
    } else CHECK(ccl_control(&r,kind,p,sizeof p) && !c.invalid);
    run();
    CHECK(ram[0x411bfd]==c.parts && ram[0x411bfe]==c.part);
    for(unsigned i=0;i<sizeof *s;i++) if(((uint8_t *)s)[i]!=ram[BASE+i]) {
#ifdef ARM_ORACLE
        hex(BASE+i); hex(((uint8_t *)s)[i]); hex(ram[BASE+i]);
#else
        fprintf(stderr,"offset %x C %x ARM %x\n",BASE+i,((uint8_t *)s)[i],ram[BASE+i]);
#endif
        CHECK(0);
    }
    CHECK(!memcmp(ram+PACKET,p,sizeof p));
}

/* Carry the same C and ARM snapshots through an entire transaction. */
static unsigned stream_steps;
/* Feed the actual byte-swapped CCL outputs into the downstream decoder.
 * Validate the logical fragment against the padded SP payload, including CRC. */
static unsigned frames_seen,fragments;
static MessageProcessor receiver;
static U downstream(U fn,U a,U b,U c,U d)
{
    (void)fn; (void)a; (void)b; (void)c; (void)d;
    return 0;
}
static void no_reply(unsigned thread,const uint8_t *p,unsigned n)
{
    (void)thread; (void)p; (void)n;
    CHECK(0);
}
static void consume(const CclState *s)
{
    for(unsigned i=0;i<count;i++) {
        struct Effect *e=logbook+i;
        if(e->fn!=0x7eb60 || e->bytes[1]!=9) continue;
        CHECK(process_frame(&receiver,e->bytes,e->c));
        frames_seen++;
        if(e->a==0x105) {
            CHECK(s->width<=24 && s->cursor>=s->width);
            CHECK(receiver.ram[0x176fa]==s->format);
            CHECK(receiver.ram[0x874]==(s->confirmed&15));
            CHECK(receiver.ram[0x176e0]==s->blocks+1);
            for(unsigned j=0;j<s->width;j++)
                CHECK(receiver.ram[0x176e2+(j^1)]==s->data[s->cursor-s->width+j]);
            fragments++;
        }
    }
}
static void step(Router *r,uint8_t *p,unsigned n)
{
    count=seen=allocated=0;
    kind=WORKER; event=p[6]+256u*p[7]; phase=r->phase;
    r->message=p; r->available=n; packet_size=n;
    memcpy(ram+PACKET,p,n);
    route_worker(r,CCL,event,PACKET,p[4],event,n);
    CHECK(!r->ccl->invalid);
    run();
    CHECK(!memcmp(ram+PACKET,p,n));
    CHECK(!memcmp(ram+BASE,&r->ccl->state,sizeof(CclState)));
    consume(&r->ccl->state);
    stream_steps++;
}

static void stream(void)
{
    receiver.service=downstream; receiver.post=no_reply;
    unsigned previous=fragments;
    static const uint8_t config[CONFIG_SIZE]={[82]=0x56,[83]=0x34,[84]=0x12};
    Codeplug book={.config=config,.size=sizeof config};
    Ccl c={.post=post};
    Router r={.service=record,.phase=1,.ccl=&c,.ccl_thread=0x1234,.reset=3};
    uint8_t buf[320],payload[256];
    unsigned mode=1+trial%3;
    unsigned prefix=mode==1?2:mode==2?38:0;
    unsigned limit=255-prefix;
    unsigned length=trial/18==0?0:trial/18==1?limit:trial*13%(limit+1);
    unsigned format=(unsigned[]){7,8,10}[trial/6%3];
    Session session={.book=&book,.router=&r,.post=post,.data_message=buf,.data_capacity=sizeof buf,
          .data_payload=payload,.data_size=length,.data_mode=mode,.data_tag=9,.data_options={format,format},
          .current_kind=1+trial/3%2,.link_slot=1,.other_id=0x123456};
    r.session=&session;
    for(unsigned i=0;i<sizeof payload;i++) payload[i]=trial+i*73;
    memset(ram+BASE,0,sizeof c.state);
    ram[BASE+5]=1;
    write_mem(&cpu,0x42eb08,r.ccl_thread,4);
    uint8_t init[21]={0,5,0,3,2,0,0xfa,5,9,0,150,0,160,0,1,3,1,2,1,255,255};
    step(&r,init,sizeof init);
    count=0;
    session_dispatch(&session,1,0);
    CHECK(count && logbook[count-1].a==0x4cf && logbook[count-1].c==length+prefix+37);
    step(&r,buf,length+prefix+37);
    CclState *s=&c.state;
    unsigned blocks=s->blocks,width=s->width;
    CHECK(blocks && width && s->size==length+prefix+4);
    CHECK(!memcmp(s->data+prefix,payload,length));
    uint8_t done[12]={0,9,0,5,1,0,0x19,1,2,0};
    unsigned seen_blocks=0,headers=0,preambles=0;
    while(s->step!=255) {
        CHECK(s->phase==2 || s->phase==4);
        unsigned before=s->step;
        step(&r,done,sizeof done);
        if(before==4) preambles++;
        if(before==22) headers++;
        if(before==23) {
            seen_blocks++;
            CHECK(s->cursor==width*seen_blocks && s->blocks==blocks-seen_blocks);
        }
        CHECK(headers<=1 && preambles<=24 && seen_blocks<=blocks);
    }
    CHECK(fragments-previous==blocks);
    CHECK(headers==1 && preambles==23 && seen_blocks==blocks);
    done[6]=0x32;
    step(&r,done,sizeof done);
    if(s->phase==3) {
        uint8_t reply[32]={0,9,0,5,1,0,0x11,1,20,0};
        reply[19]=1; reply[26]=trial%2?8:0;
        step(&r,reply,sizeof reply);
    }
    CHECK(s->phase==1 && !s->active && !s->offset && !s->cursor);
}

int main(void)
{
#ifndef ARM_ORACLE
    load_constants(&cpu);
#endif
    /* All 56 phase-specific branches and the five type-2 commands. */
    static const unsigned routes[][21]={
        {0xd1,0xd7,0x110,0x111,0x112,0x113,0x115,0x118,0x119,0x130,0x132,
         0x4ce,0x4cf,0x4d0,0x4d1,0x4d3,0x4d4,0x4d6,0x4e7},
        {0xc8,0xd1,0x111,0x112,0x119,0x132,0x4ce,0x4cf,0x4d1,0x4d3},
        {0xc9,0xd1,0x111,0x112,0x115,0x118,0x4e7},
        {0xd1,0xd6,0x119,0x132,0x4d1,0x4d3,0x4e7,0x4ea},
        {0xca,0x110,0x113,0x115,0x118,0x11a,0x131,0x4ce,0x4cf,0x4d1,0x4d3,0x4e9},
        {0x4d5,0x4d8,0x5fa,0x5fc,0x5ff}
    };
    kind=WORKER;
    for(unsigned i=0;i<6;i++) for(unsigned j=0;routes[i][j];j++) {
        phase=i%5+1; event=routes[i][j];
        for(trial=0;trial<128;trial++) exercise();
    }
    static const U ops[]={0x3b40c,0x3b554,0x3b30c,0x3b32c,0x3b64c,0x3a130,0x39498,0x38308,
        0x38384,0x394b0,0x3a154,0x386b8,0x39194,0x3879c,0x38844,0x388e8,0x38910,
        0x3a190,0x3a194,0x38914,0x390b4,0x3939c,0x39558,0x399bc,0x39a58,0x39e54,
        0x39fdc,0x39f18,0x39fe0,0x3a0e8,0x3a198,0x37eac,0x38020,0x392d0,0x395d0,0x39d48,0x3aa34,0x39724,0x38924,0x38a78,0x39a70,0x390f8,0x39074,0x3a800,0x3a1e0,0x3a32c,0x3a61c,0x3a898,0x38cc0,0x38f2c,0x39728,0x36df0};
    for(unsigned i=0;i<sizeof ops/sizeof *ops;i++) {
        kind=ops[i];
        for(trial=0;trial<(kind==0x38384 ? 4096u : 1024u);trial++) exercise();
    }
    for(trial=0;trial<360;trial++) stream();
#ifdef ARM_ORACLE
    CHECK(cases==64128);
    print("64128 CCL cases + 360 streams match stock ARM\ndone\n");
#else
    CHECK(cases==64128);
    printf("%u stream steps, %u downstream frames and %u fragments\n",stream_steps,frames_seen,fragments);
    puts("64128 CCL cases + 360 streams match translated ARM");
#endif
    return 0;
}

/* Run original translated branches, trapping only external service calls.
 * Compare ordered effects, outgoing bytes, released input and persistent RAM. */
#include "events.h"
#include "receive.h"
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { INPUT=0x500000, HEAP=0x510000, STACK=0x600000, END=0x8000,
       CONFIG=0x42591e, TIMER=0x652340, CHANNEL=3, SECONDARY=5 };
static uint8_t packet[2048];
#ifdef ARM_ORACLE
#include "at_arm.h"
#include "codeplug.h"
#else
#include "flows.h"
static uint8_t ram[0x700000];
#endif
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static unsigned kind,trial,mode,wake,fail,count,seen,tests;
static struct Effect { U target,a,b; uint8_t data[2048]; } logbook[16];
#ifndef ARM_ORACLE
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"event %x trial %u pc %x effect %u/%u line %d: %s\n",kind,trial,cpu.pc,seen,count,__LINE__,#x); exit(1); } } while (0)
#endif
static void record_call(uintptr_t fn, uintptr_t a, uintptr_t b)
{
    CHECK(count<16);
    if (a==(uintptr_t)packet) a=INPUT;
    logbook[count].target=fn;
    logbook[count].a=a;
    logbook[count++].b=b;
}
static unsigned query_mode(unsigned selector)
{
    record_call(0x72c90,CHANNEL,selector);
    return mode;
}
static unsigned query_wake(void) { record_call(0x57d74,0,0); return wake; }
static void buffer(U fn,const uint8_t *p,unsigned n)
{
    CHECK(n<=2048);
    record_call(fn,0,n);
    memcpy(logbook[count-1].data,p,n);
}
static void transmit(const uint8_t *p,unsigned n) { buffer(0x4d320,p,n); }
static void post(const uint8_t *p,unsigned n) { buffer(0x7eb60,p,n); }
static uint32_t create(unsigned callback,unsigned interval)
{
    record_call(CREATE_TIMER,callback,interval);
    return TIMER;
}
static uint8_t temp[2048];
static uint8_t *allocate(size_t n) { CHECK(n<=sizeof temp); return fail ? NULL : temp; }
static void discard(uint8_t *p) { CHECK(p==temp); }
static void compare(void)
{
    CHECK(seen<count);
    struct Effect *e=&logbook[seen++];
    U *r=cpu.r;
#ifndef ARM_ORACLE
    if(e->target!=cpu.pc) fprintf(stderr,"expected %x\n",e->target);
#endif
    CHECK(e->target==cpu.pc);
    switch (cpu.pc) {
    case 0x4d320:
        if (r[1]!=e->b || memcmp(ram+r[0],e->data,e->b)) {
#ifndef ARM_ORACLE
            for (unsigned i=0;i<r[1] && i<50;i++) fprintf(stderr,"%02x",ram[r[0]+i]);
            fprintf(stderr," ARM\n");
            for (unsigned i=0;i<e->b && i<50;i++) fprintf(stderr,"%02x",e->data[i]);
            fprintf(stderr," C\n");
#endif
            CHECK(0);
        }
        break;
    case 0x7eb60:
        CHECK(r[0]==(U)(e->data[6]+256*e->data[7]) && r[2]==e->b && r[3]==0x1234);
        CHECK(!memcmp(ram+r[1],e->data,e->b));
        break;
    case CREATE_TIMER:
        CHECK(!r[2] && r[1]==e->a && r[3]==e->b && !read_mem(&cpu,r[13],4));
        r[0]=TIMER;
        break;
    case START_TIMER:
        CHECK(r[0]==e->a && r[1]==e->b && r[2]==15000);
        break;
    case 0x72c90:
        CHECK(r[0]==e->a && r[1]==e->b);
        r[0]=mode;
        break;
    case 0x57d74: r[0]=wake; break;
    default:
        if (e->a || cpu.pc==0x2f910 || cpu.pc==0x2f548) CHECK(e->a==r[0]);
        if (cpu.pc==0x29510 || cpu.pc==0x3071c) CHECK(e->b==r[1]);
    }
}

static int full;
static Controller model,device;

static void prepare_controller(EventState *s,unsigned t)
{
    Controller c={0};
    s->enabled=ram[0x411bfc]=1;
    s->draining=ram[0x4179a2]=0;
    s->flags.started=ram[0x411bf1]=0;
    s->flags.busy=ram[0x411bf6]=kind ? t%3==1 : 0;
    s->timer=kind==0x12bf && (t&2) ? TIMER : 0;
    write_mem(&cpu,0x411bf8,s->timer,4);
    c.mode=t%3;
    c.scan_index=CHANNEL;
    c.contact_index=t%7 ? 5 : 255;
    c.secondary_selected=1;
    c.power=t%4;
    c.monitor=s->tone=s->monitor=ram[0x41b6fa]=t&1;
    c.tone=s->option=ram[CONFIG+96]=t&1;
    c.scan=s->inhibit=ram[0x42ea99]=(t%11)==3;
    c.allow_call=t%3;
    c.enabled=(t%17)!=0;
    ram[0x42dae9]=0;
    ram[0x42daea]=1;
    c.self_id=0x432145;
    write_mem(&cpu,CONFIG+82,c.self_id,4);
    c.manual=ram[CONFIG+7169]=0x32;
    c.channel_id=!(t%23) ? 0 : !(t%19) ? UINT32_MAX : !(t%13) ? 65535 : 0x345;
    c.access=t%5;
    write_mem(&cpu,CONFIG+10899+CHANNEL*67,c.access,2);
    ram[CONFIG+10854+CHANNEL*67]=c.mode;
    c.contact_kind=t%4;
    c.contact_valid=t%5;
    c.fallback=ram[0x4013c6]=t%7 ? 2 : 255;
    c.contact_id=0x134567;
    c.default_id=0x031245;
    c.call_option=t%6;
    c.pending=ram[0x4176c0]=9;
    c.special=ram[0x41b6c9]=8;
    c.channel_flag=ram[0x41b902]=7;
    c.active_call=6;
    write_mem(&cpu,0x411bf4,6,2);
    for (unsigned i=0;i<256;i++) {
        c.records[i]=0x200+i;
        write_mem(&cpu,CONFIG+10852+67*i,c.records[i],2);
    }
    for (unsigned i=0;i<16;i++) {
        c.bank[i]=i==0 && !c.enabled ? 0 : c.records[255-i];
        write_mem(&cpu,CONFIG+10054+2*i,c.bank[i],2);
    }
    s->active.id=c.records[CHANNEL];
    for (unsigned i=0;i<4;i++) c.keys[i]=ram[CONFIG+152+i]=(t/4+i)%32;
    for (unsigned i=0;i<sizeof c.sms;i++) c.sms[i]=i*37+t;
    c.sms[10]=t%3;
    c.sms[11]=t%5;
    c.sms[12]=t%161;
    memcpy(ram+0x421f80,c.sms,sizeof c.sms);
    for (unsigned i=0;i<9;i++) c.encoded[i]=ram[0x42dadb+i]=i+t;
    for (unsigned i=0;i<160;i++) c.decoded[i]=ram[0x42db00+i]=i+t;
#ifdef BOOK_ORACLE
    /* The unmodified ARM lookups read exactly the same synthetic RAM.
     * Leave gaps in the contact list to exercise ordinal -> slot mapping. */
    unsigned primary=t%17,secondary=32+t%23,scanning=128+t%32;
    write_mem(&cpu,0x4257e4,primary,2);
    write_mem(&cpu,0x4013da,secondary,2);
    write_mem(&cpu,0x42ea66,scanning,2);
    unsigned index=kind==0x110c ? CHANNEL :
        selected_channel(c.scan,s->alternate,primary,secondary,scanning);
    uint8_t *record=ram+CONFIG+CHANNEL_BASE+index*CHANNEL_SIZE;
    record[2]=c.mode;
    record[7]=c.allow_call;
    record[8]=c.power;
    record[38]=kind==0x110c ? t%5+1 : t%3+1;
    record[41]=c.call_option;
    write_mem(&cpu,CONFIG+CHANNEL_BASE+index*CHANNEL_SIZE+47,c.access,2);
    for (unsigned i=0;i<3;i++) {
        unsigned base=CONFIG+CONTACT_BASE+CONTACT_SIZE*(3+i*7);
        ram[base]=1;
        ram[base+1]=(i+t)%4;
        write_mem(&cpu,base+18,0x231200+5*t+i,4);
    }
    write_mem(&cpu,CONFIG+CONTACT_BASE+18,c.default_id,4);
    Codeplug book={ram+CONFIG,CONFIG_SIZE,ram+0x4003a8,ram+0x400208};
    CHECK(load_channel(&c,&book,index));
    s->active.mode=channel_query(&book,primary,CHANNEL_MODE);
    s->secondary.mode=channel_query(&book,secondary,CHANNEL_MODE);
    s->active.eligible=channel_query(&book,primary,41);
    s->secondary.eligible=channel_query(&book,secondary,41);
#endif
    device=model=c;
    s->controller=&model;
}

static unsigned full_packet(unsigned t)
{
    if (kind && kind!=0x1012) {
        for (unsigned i=0;i<420;i++) packet[i]=i*5+t;
        packet[4]=t;
        packet[5]=0;
        packet[6]=kind;
        packet[7]=kind>>8;
        packet[8]=t%10;
        packet[9]=0;
        packet[10]=t;
        packet[11]=t/4;
        packet[12]=t%9;
        if (kind==0x110c) { packet[14]=CHANNEL; packet[15]=0; }
        if (kind==0x1011) packet[20]=t%5;
        if (kind==0x1016) { mode=t/5%3; packet[10]=t%13 ? t%5 : 112+t%2; packet[16]=t/3%4; }
        if (kind==0x12ab || kind==0x12ad) {
            packet[12]=t%7; packet[13]=t%25; packet[14]=t%5;
            if (t&1) packet[10]=packet[11]=0;
        }
        if (kind==0x12a7) memset(packet+13,0,3);
        if (kind==0x12cf) packet[10]=t%20;
        if (kind==0x12f8 || kind==0x132d) packet[11]=packet[13]=0;
        if (kind==0x1350) packet[18]=t%6;
        if (kind==0x1283) packet[10]=4;
        if (kind==0x1275) { packet[10]=1; packet[12]=t; }
        if (kind==0x12a5) packet[11]=t%5;
        return 420;
    }
    if (kind) {
        packet[14]=t%5;
        packet[17]=t%161;
        if (t&1) memset(packet+28+packet[17]/2,0,packet[17]-packet[17]/2);
        return 192;
    }
    unsigned cmd=t>>10, variant=t%1024;
    unsigned n=32;
    memset(packet,0,128);
    packet[0]=0x68;
    packet[1]=cmd;
    packet[3]=variant%13==0 ? 0 : variant%7==0 ? 255 : 1;
    for (unsigned i=0;i<n;i++) packet[8+i]=(i*17+t)&255;
    if (cmd==6) packet[8]=variant%8==7 ? 255 : variant%8;
    if (cmd==0x19) packet[8]=0;
    if (cmd==0x38 || cmd==0x39) packet[8]=1;
    if (cmd==0x3a) {
        packet[8]=1+(t/2)%2;
        packet[9]=t%2;
        if (variant>512) packet[8]=0;
    }
    if (cmd==0x84) packet[8]=3;
    if (cmd==0x86 && variant<128) {
        memset(packet+8,1,n);
        packet[21]=4;
        packet[26]=variant%40;
    }
    packet[7]=n;
    packet[8+n]=0x10;
    return n+9;
}

#ifdef ARM_ORACLE
#include "at_oracle.h"
#else
static void run(U pc, unsigned size)
{
    cpu.pc=pc;
    cpu.r[0]=kind;
    cpu.r[1]=INPUT;
    cpu.r[2]=size;
    cpu.r[13]=STACK;
    cpu.r[14]=END;
    unsigned alloc=HEAP;
    for (unsigned i=0;cpu.pc!=END;i++) {
        CHECK(i<100000 && !cpu.stop);
        U *r=cpu.r;
        if (full) {
            int handled=1;
            switch (cpu.pc) {
            case 0x72c90:
                if (kind && kind!=0x110c) { handled=0; break; }
                CHECK(r[0]==CHANNEL);
                switch (r[1]) {
                case 0: r[0]=device.channel_id; break;
                case 1: r[0]=device.mode; break;
                case 2: r[0]=device.allow_call; break;
                case 6: r[0]=device.power; break;
                case 17: r[0]=44; break;
                case 37: r[0]=device.call_option; break;
                default: CHECK(0);
                }
                break;
            case 0x66b78: CHECK(r[0]==44); r[0]=device.contact_index; break;
            case 0x57fa0: r[0]=r[0] ? device.contact_id : device.default_id; break;
            case 0x57fd0: r[0]=device.contact_kind; break;
            case 0x57fe8: r[0]=device.contact_valid; break;
            case 0x57d4c: r[0]=device.self_id; break;
            case 0xa0a6c:
                if (r[0]==INPUT) handled=0;
                else CHECK(r[0]>=HEAP && r[0]<alloc);
                break;
            case 0xae510:
                CHECK(r[0]>=HEAP && r[0]+r[2]<=alloc && r[1]>=INPUT && r[1]+r[2]<=INPUT+size);
                memcpy(ram+r[0],ram+r[1],r[2]);
                break;
            case 0xae76c:
                CHECK((r[0]>=HEAP && r[0]+r[2]<=alloc) || r[0]==0x421f80+13 ||
                      (r[0]>=STACK-256 && r[0]+r[2]<=STACK));
                memset(ram+r[0],r[1],r[2]);
                break;
            default:
                if (cpu.pc>=0x29510 && cpu.pc<0x33750) {
                    execute_one(&cpu);
                    continue;
                }
                handled=0;
            }
            if (handled) { cpu.pc=r[14]; continue; }
        }
        switch (cpu.pc) {
        case 0x40678: r[0]=0; break; /* diagnostic logging off */
        case 0xa09fc:
            CHECK(r[0]<=2048 && alloc<STACK-2048);
            r[0]=(fail && cpu.site==0x30894) ? 0 : alloc;
            alloc+=2048;
            break;
        case 0xae76c:
            CHECK(r[0]>=HEAP && r[0]+r[2]<=alloc);
            memset(ram+r[0],r[1],r[2]);
            break;
        case 0x5e850: r[0]=CHANNEL; break;
        default: {
            U p=cpu.pc;
            if ((p>=0x33750 && p<0x358b4) || (p>=0x3264c && p<0x32938) ||
                (p>=0x297e4 && p<0x297f8) || (p>=0x2a0c4 && p<0x2a1c0) ||
                (p>=0x2a46c && p<0x2a598) || (p>=0x2e770 && p<0x2e998) ||
                (p>=0x30864 && p<0x3092c)) {
                execute_one(&cpu);
                continue;
            }
            compare();
        }}
        cpu.pc=cpu.r[14];
    }
    CHECK(!cpu.stop && seen==count && cpu.r[13]==STACK);
}

#endif
static void channel(U n,EventChannel c)
{
    U addr=CONFIG+10852+n*67;
    write_mem(&cpu,addr,c.id,2);
    ram[addr+2]=c.mode;
    ram[addr+8]=c.power;
    ram[addr+25]=c.eligible;
}

static void exercise(unsigned code,unsigned t, unsigned entry)
{
    trial=t;
    kind=code;
    count=seen=0;
    mode=t%3;
    wake=t&1;
    fail=(t==63);
    EventState s={.query_mode=query_mode,.query_wake=query_wake,.send=transmit,
        .post=post,.create_timer=create,.allocate=allocate,.discard=discard,.call=record_call};
    s.enabled=ram[0x411bfc]=(t%5)!=2;
    s.flags.started=ram[0x411bf1]=t&1;
    s.flags.option=ram[0x42202e]=t>>1&1;
    s.flags.busy=ram[0x411bf6]=t>>2&1;
    s.alternate_call=ram[0x411bf0]=t&1;
    s.pending_key=ram[0x400033]=t%8;
    s.queued=t%3;
    write_mem(&cpu,0x4179a0,s.queued,2);
    s.draining=ram[0x4179a2]=(t%7)==3;
    s.timer=(t&2) ? TIMER : 0;
    write_mem(&cpu,0x411bf8,s.timer,4);
    s.alternate=ram[0x41b901]=t&1;
    s.alternate_valid=ram[0x4013c9]=(t%5)!=1;
    s.allow_mode1=ram[CONFIG+147]=(t%4)!=1;
    s.monitor=ram[0x41b6fa]=s.tone=t>>2&1;
    s.option=ram[CONFIG+96]=0x37;
    s.blocked=ram[0x4257b5]=(t%11)==5;
    s.inhibit=ram[0x42ea99]=(t%13)==6;
    s.sleep_enabled=ram[CONFIG+94]=(t%7)!=1;
    s.active=(EventChannel){0x3456,t%3,0x45,t&1};
    s.secondary=(EventChannel){0x4321,t/4%3,0,t>>3&1};
    write_mem(&cpu,0x4257e4,CHANNEL,2);
    write_mem(&cpu,0x4013da,SECONDARY,2);
    channel(CHANNEL,s.active);
    channel(SECONDARY,s.secondary);
    ram[0x42dae9]=2;
    for (unsigned i=0;i<16;i++) {
        s.bank[i]=i==t%17 ? s.active.id : i;
        write_mem(&cpu,CONFIG+10054+2*(50+i),s.bank[i],2);
    }
    write_mem(&cpu,0x42eb04,0x1234,4);
    unsigned n=(t*37)%1025;
    if (kind==0x133e || kind==0x136e) n=4;
    unsigned size=n+(kind ? 12 : 9);
    for (unsigned i=0;i<size;i++) packet[i]=(uint8_t)(i*19+t);
    if (kind) {
        packet[6]=kind;
        packet[7]=kind>>8;
        packet[8]=n;
        packet[9]=n>>8;
        packet[10]=(t/8)%8;
    } else {
        packet[0]=0x68;
        packet[1]=t/64;
        packet[4]=packet[5]=0;
        packet[6]=n>>8;
        packet[7]=n;
        packet[size-1]=0x10;
        uint16_t check=frame_checksum(packet,size);
        if (t%3) {
            packet[4]=check>>8;
            packet[5]=check^(t%3==2);
        }
    }
    if (full) {
        prepare_controller(&s,t);
        size=full_packet(t);
        fail=0;
    }
    memcpy(ram+INPUT,packet,size);
    if (entry==SLEEP_CALLBACK) sleep_expired(&s);
    else if (entry==0x33844) restart_idle(&s);
    else CHECK(route_event(&s,kind,packet,size));
    run(entry,size);
    CHECK(!memcmp(ram+INPUT,packet,size));
    CHECK(ram[0x411bf1]==s.flags.started && ram[0x42202e]==s.flags.option);
    CHECK(ram[0x411bf6]==s.flags.busy && ram[0x411bfc]==s.enabled);
    CHECK(ram[0x4179a2]==s.draining && read_mem(&cpu,0x4179a0,2)==s.queued);
    CHECK(ram[0x400033]==s.pending_key && read_mem(&cpu,0x411bf8,4)==s.timer);
    if (full) {
        CHECK(!memcmp(model.sms,ram+0x421f80,sizeof model.sms));
        CHECK(model.pending==ram[0x4176c0] && model.special==ram[0x41b6c9]);
        CHECK(model.channel_flag==ram[0x41b902] && model.active_call==read_mem(&cpu,0x411bf4,2));
        CHECK(s.alternate_call==ram[0x411bf0]);
    }
#ifndef ARM_ORACLE
    if(full) for(unsigned i=0;i<count;i++) {
        struct Effect *e=logbook+i;
        uint8_t *data=e->data;
        unsigned code=kind ? kind : t>>10;
        if(e->target==0x7eb60) observe(kind!=0,code,1,data[4],data[6]+256u*data[7]);
        if(e->target==0x4d320) observe(kind!=0,code,0,data[2],data[1]);
    }
#endif
    tests++;
}

#ifdef ARM_ORACLE
int main(void)
#else
int main(int argc,char **argv)
#endif
{
#ifndef ARM_ORACLE
    load_constants(&cpu);
    memcpy(ram+0x400020,ram+0x15bbf8,72656);
    for (unsigned i=1;i<65536;i++) exercise(i,0,0x33974);
    for (unsigned i=0;i<256*64;i++) exercise(0,i,0x33974);
    for (unsigned t=1;t<64;t++) {
        exercise(0x4ec,t,0x33974);
        for (unsigned i=0x1010;i<=0x136e;i++) exercise(i,t,0x33974);
        exercise(0,t,SLEEP_CALLBACK);
        exercise(0,t,0x33844);
    }
#else
    memcpy(ram+0x400020,ram+0x15bbf8,72656);
#endif
    full=1;
    for (unsigned i=0;i<256;i++) {
        unsigned cases=i==6 || i==0x3a ? 1024 : 256;
        for (unsigned j=0;j<cases;j++) exercise(0,i*1024+j,0x33974);
    }
#ifdef BOOK_ORACLE
    for (unsigned i=0;i<1024;i++) exercise(0x110c,i,0x33974);
    CHECK(tests==68096);
    print("68096 controller cases with stock ARM channel and contact lookups agree with C\ndone\n");
#else
    for (unsigned i=0;i<1024;i++) exercise(0x1012,i,0x33974);
    for (unsigned i=0;i<159;i++) {
        unsigned event=event_at(i);
        CHECK(event && (!i || event>event_at(i-1)));
        if (event!=0x1012)
            for (unsigned j=0;j<256;j++) exercise(event,j,0x33974);
    }
    CHECK(!event_at(159));
#ifdef ARM_ORACLE
    CHECK(tests==108544);
    print("108544 stock ARM controller cases agree with C\ndone\n");
#else
    CHECK(!save_flows(argc>1 ? argv[1] : NULL));
    printf("%u AT dispatcher, confirmation, timer and sleep cases OK\n",tests);
#endif
#endif
    return 0;
}

#include "app_events.h"
#include "machine.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

enum { PACKET=0x500000, STACK=0x600000, END=0x8000 };
static unsigned kind,trial,count,seen;
#ifdef ARM_ORACLE
#include "at_arm.h"
#else
static uint8_t ram[0x700000];
#define CHECK(e) do { if(!(e)) { fprintf(stderr,"%x %u %x line %d %s\n",kind,trial,cpu.pc,__LINE__,#e); exit(1); } } while(0)
#endif
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static struct Action { U fn,a,b,c,d; } effects[32];

static U result(U fn,U a,U b)
{
    if(fn==0x72c90 && b==1) return 1+trial/7%2;
    if(fn==0x72c90 && b==17) return trial%201;
    if(fn==0x87a5c) return trial%5!=1;
    if(fn==0x72c90) return b==14?trial%2:(a+trial)%39;
    if(fn==0x85d1c) return trial%256;
    if(fn==0x95284 || fn==0x3f1c8 || fn==0x86d00 || fn==0x86e4c) return trial/5%2;
    return 0;
}
static U emit(U fn,U a,U b,U c,U d)
{
    CHECK(count<32);
    effects[count++]=(struct Action){fn,a,b,c,d};
    return result(fn,a,b);
}
static uint8_t posted[32][28];
static void post(const uint8_t *m,unsigned n)
{
    CHECK(n<=28 && count<32);
    memcpy(posted[count],m,n);
    emit(0x7eb60,m[6]+256u*m[7],0x510000,n,m[1]==4?44:11);
}
static U compare(U fn,U a,U b,U c,U d)
{
    if(fn==0xa09fc) { CHECK(a<=28 && a>=12); return 0x510000; }
    CHECK(seen<count);
    struct Action x=effects[seen++];
#ifndef ARM_ORACLE
    if(fn!=x.fn) fprintf(stderr,"expected %x got %x\n",x.fn,fn);
#endif
    CHECK(fn==x.fn);
    switch(fn) {
    case 0x7eb60:
        CHECK(a==x.a && b==x.b && c==x.c && d==x.d && !memcmp(posted[seen-1],ram+b,c)); break;
    case 0x841cc: case 0x97710: CHECK(d==x.d); /* fall through */
    case 0x870a4: CHECK(c==x.c); /* fall through */
    case 0x47168: case 0x86c64: case 0x8532c: case 0x86a54: case 0x8662c:
    case 0x976d8: case 0x72c90: case 0x85068: case 0x85d1c: CHECK(b==x.b); /* fall through */
    case 0x976a0: case 0x483f8: case 0x855dc: case 0x84d78: case 0xa83b0:
    case 0x866b8: case 0x87db0: case 0x85e48: case 0x86d00: case 0x87bd4:
    case 0x9e4dc: case 0xa0a6c: CHECK(a==x.a); break;
    }
    return result(fn,a,b);
}
#ifdef ARM_ORACLE
#define SERVICE(addr) U arm_service_##addr(U a,U b,U c,U d) { \
    cpu.pc=0x##addr; return compare(cpu.pc,a,b,c,d); }
SERVICE(841cc) SERVICE(97710) SERVICE(7eb60) SERVICE(a09fc) SERVICE(976d8) SERVICE(72c90)
 SERVICE(85d1c) SERVICE(976a0) SERVICE(483f8) SERVICE(47168)  SERVICE(8532c)  SERVICE(8662c)
 SERVICE(a83b0) SERVICE(866b8) SERVICE(87db0)
SERVICE(87a5c) SERVICE(865cc)  SERVICE(87bd4) SERVICE(9e4dc) SERVICE(a0a6c) SERVICE(95284)
SERVICE(3f1c8) SERVICE(8641c) SERVICE(864d8) SERVICE(87af0) SERVICE(86548) SERVICE(86b8c) SERVICE(8523c) SERVICE(864a0) SERVICE(862f8) SERVICE(85310) SERVICE(48694)
SERVICE(a1834) SERVICE(87c00)
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
#endif

static void sync_fields(Application *s,int init)
{
#define FIELD(name,n) do { if(init) memcpy(ram+n,&s->name,sizeof s->name); \
    else CHECK(!memcmp(ram+n,&s->name,sizeof s->name)); } while(0)
    FIELD(previous,0x4383b0); FIELD(up,0x40ea25); FIELD(notice_id,0x4383ac);
    FIELD(state,0x438388); FIELD(call,0x4383c4); FIELD(source,0x4383f4);
    FIELD(scanning,0x41fcfa); FIELD(enabled,0x41fcfb); FIELD(secondary,0x41fcfc);
    FIELD(locked,0x41fcfd); FIELD(transition,0x41fcfe); FIELD(awake,0x40ea24);
    FIELD(notify,0x4383a8); FIELD(standby,0x41fd08); FIELD(saved_channel,0x40ea26);
#undef FIELD
    if(init) {
        write_mem(&cpu,0x42eb04,11,4); write_mem(&cpu,0x42eb14,44,4);
        write_mem(&cpu,0x41fd00,0x42dae6,4); write_mem(&cpu,0x41fd04,0x42591e,4);
        memcpy(ram+0x42dae6,s->global,26); memcpy(ram+0x42591e,s->config,6064);
    } else {
        CHECK(!memcmp(ram+0x42dae6,s->global,26));
        CHECK(!memcmp(ram+0x42591e,s->config,6064));
    }
}

static void exercise(void)
{
    uint8_t global[26]={0},config[6064]={0},p[32]={0};
    Application s={.service=emit,.post=post,.config=config,.global=global,.enabled=trial%3!=1,
        .scanning=trial%3==0,.secondary=trial%3==1,.saved_channel=89,.locked=trial%7==2,
        .transition=trial%4,.awake=trial%5==1,.notify=trial/3%2,.standby=trial/7%2};
    for(U i=0;i<30;i++) s.state[i]=i+trial;
    for(U i=0;i<20;i++) s.call[i]=trial-i;
    s.call[8]=trial%11; s.call[16]=trial/3%4; s.call[13]=trial/7%2;
    s.state[13]=trial/5%4; s.state[14]=trial/13%3; s.state[8]=trial%5;
    memset(s.state,0,4); s.state[0]=trial%17;
    s.state[6]=trial%256; s.state[7]=0;
    config[117]=trial%4; config[118]=trial; config[94]=trial/11%2;
    config[114]=trial+4; config[115]=trial+8; config[82]=55; config[85]=236;
    global[3]=trial%16; global[4]=trial%23; global[9]=trial%2; global[15]=trial%17;
    s.up=trial/13%2; s.notice_id=trial*301;
    for(U i=0;i<20;i++) s.previous[i]=trial*13+i;
    for(U i=153;i<=157;i++) config[i]=(trial/36+i)%39;
    config[90]=trial%8;
    if(trial%201) {
        U off=1664+22*(trial%201-1);
        config[off+1]=trial%4; config[off+18]=trial; config[off+19]=trial>>3;
    }
    p[6]=kind; p[7]=kind>>8; p[8]=20;
    for(U i=10;i<30;i++) p[i]=trial+i*23;
    p[10]=trial%4; p[11]=0; p[12]=trial%14; p[13]=0;
    p[14]=trial%7?trial:trial+1; p[15]=0; p[16]=trial; p[17]=0;
    p[18]=trial%7; p[19]=trial/3%2; p[20]=trial/7%4;
    if(kind==0xe24) {
        s.enabled=trial/36%3!=1;
        s.secondary=trial/108%3==1;
        s.scanning=trial/324%4==1;
        s.state[9]=trial/29%16;
        s.state[13]=trial/23%4; s.state[14]=trial/59%7;
        s.state[16]=trial/7%2; p[10]=trial%12; p[11]=0xfa+trial/12%3; }
    if(kind==0x1103) p[10]=trial%101;
    if(kind==0x1014) p[19]=(unsigned[]){4,13,17,3}[trial/11%4];
    if(kind==0x1018) p[11]=trial/5%2?17:2;
    if(kind==0x1120 && trial%3) p[16]++;
    count=seen=0;
    sync_fields(&s,1);
    memcpy(ram+PACKET,p,sizeof p);
    CHECK(application_event(&s,kind,p,sizeof p));
    emit(DISCARD_MESSAGE,PACKET,0,0,0);
#ifdef ARM_ORACLE
    ((void (*)(U))0x8598c)(PACKET);
#else
    cpu.pc=0x8598c; cpu.r[0]=PACKET; cpu.r[13]=STACK; cpu.r[14]=END;
    for(unsigned steps=0;cpu.pc!=END;steps++) {
        CHECK(!cpu.stop && steps<1000);
        U a=cpu.pc;
        if(a==0xa09fc || (seen<count && a==effects[seen].fn)) {
            cpu.r[0]=compare(a,cpu.r[0],cpu.r[1],cpu.r[2],cpu.r[3]);
            cpu.pc=cpu.r[14];
        } else if(a==0xae510) {
            CHECK(cpu.r[0]==0x4383b0 && cpu.r[1]==0x4383c4 && cpu.r[2]==20);
            memcpy(ram+cpu.r[0],ram+cpu.r[1],20); cpu.pc=cpu.r[14];
        } else if(a==0xae76c) {
            CHECK(cpu.r[0]==0x510000 || cpu.r[0]==0x4383b0 || cpu.r[0]==0x438388 || cpu.r[0]==0x4383c4);
            memset(ram+cpu.r[0],cpu.r[1],cpu.r[2]);
            cpu.pc=cpu.r[14];
        } else {
            CHECK(a>=0x84d78 && a<0x87910);
            execute_one(&cpu);
        }
    }
#endif
    CHECK(count==seen);
    sync_fields(&s,0);
}
int main(void)
{
#ifndef ARM_ORACLE
    load_constants(&cpu);
#endif
    static const U events[]={0xe24,0xe27,0x1010,0x1011,0x1013,0x1014,0x1016,0x1018,
        0x101d,0x10ff,0x1100,0x1101,0x1103,0x1108,0x1109,0x110c,0x110d,0x1120};
    for(trial=0;trial<4096;trial++)
        for(unsigned i=0;i<sizeof events/sizeof *events;i++) { kind=events[i]; exercise(); }
#ifdef ARM_ORACLE
    print("73728 APP events match stock ARM\ndone\n");
#else
    puts("73728 APP events match translated ARM");
#endif
    return 0;
}

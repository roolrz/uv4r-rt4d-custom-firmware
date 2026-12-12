#include "msgproc.h"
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

static MessageProcessor state;
static uint8_t output[40];
static U emit(U fn,U a,U b,U c,U d)
{
    CHECK(count<32);
    effects[count++]=(struct Action){fn,a,b,c,d};
    return 0;
}
static void post(unsigned thread,const uint8_t *m,unsigned n)
{
    memcpy(output,m,n);
    emit(0x7eb60,m[6]+256u*m[7],0x510000,n,thread);
}
static void blocks(const uint8_t *p,unsigned n)
{
    memcpy(output,p,10*n);
    emit(0x43540,0,n,0,0);
}
static U compare(U fn,U a,U b,U c,U d)
{
    if(fn==0x40678) return 0;
    if(fn==0xa09fc) {
        CHECK(a==15 || a==16);
        memset(ram+0x510000,0,a);
        return 0x510000;
    }
    CHECK(seen<count);
    struct Action x=effects[seen++];
#ifndef ARM_ORACLE
    if(fn!=x.fn) fprintf(stderr,"expected %x got %x\n",x.fn,fn);
#endif
    CHECK(fn==x.fn);
    if(fn==0x7eb60) {
        CHECK(a==x.a && b==x.b && c==x.c && d==x.d);
        CHECK(!memcmp(ram+b,output,c));
    } else if(fn==0x43540) {
        CHECK(b==x.b && !memcmp(ram+a,output,b*10));
    } else {
        switch(fn) {
        case 0x49ba8: case 0x3e548: case 0x4764c: case 0x4bb18: CHECK(b==x.b); /* fall through */
        case 0x4708c: case 0x4beac: case 0x463e4: case 0x470dc: case 0x40ba8:
        case 0x4703c: case 0x4ba44: case 0x47118: case 0x4ab3c: case 0xa0a6c: CHECK(a==x.a); break;
        }
    }
    return 0;
}
#ifdef ARM_ORACLE
#define SERVICE(addr) U arm_service_##addr(U a,U b,U c,U d) { \
    cpu.pc=0x##addr; return compare(cpu.pc,a,b,c,d); }
SERVICE(40678) SERVICE(a09fc) SERVICE(7eb60) SERVICE(43540) SERVICE(49ba8)
SERVICE(3e548) SERVICE(4764c) SERVICE(4bb18) SERVICE(4708c) SERVICE(4beac)
SERVICE(463e4) SERVICE(470dc) SERVICE(40ba8) SERVICE(4703c) SERVICE(4ba44)
SERVICE(47118) SERVICE(4ab3c) SERVICE(a0a6c) SERVICE(4ae70) SERVICE(8289c)
SERVICE(82888) SERVICE(45b48) SERVICE(109f8) SERVICE(10a08) SERVICE(433a8)
SERVICE(3e6a4) SERVICE(4c570) SERVICE(4ae48) SERVICE(46fd4) SERVICE(4e398)
SERVICE(4e410) SERVICE(47b20) SERVICE(4e420) SERVICE(49828) SERVICE(505c4)
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
#endif
static void set(U address,U value,U bytes)
{
    write_mem(&cpu,address,value,bytes);
    memcpy(state.ram+(address-0x400000),ram+address,bytes);
}
static void check_range(U base,U bytes)
{
    const uint8_t *p=state.ram+(base-0x400000);
    if(!memcmp(p,ram+base,bytes)) return;
    for(U i=0;i<bytes;i++) if(p[i]!=ram[base+i]) {
#ifdef ARM_ORACLE
        hex(base+i); hex(p[i]); hex(ram[base+i]);
#else
        fprintf(stderr,"%x model %x stock %x\n",base+i,p[i],ram[base+i]);
#endif
        CHECK(0);
    }
}

static void exercise(unsigned source)
{
    uint8_t p[80];
    for(U i=0;i<sizeof p;i++) p[i]=(trial*37+i*29)^(trial>>3);
    p[0]=0; p[1]=source>>8; p[4]=2; p[5]=0; p[6]=kind; p[7]=kind>>8;
    p[8]=kind==0x10b?42:kind==0x105?22:kind==0x106?20:kind==0x100?28:kind==0x660?30:
        source==0x900 && trial%2?11:12;
    p[9]=0;
    if(kind==0x10b) { p[10]=trial%6; p[11]=0; }
    if(kind==0x108) { p[11]=trial%3; p[13]=(trial/3%4)*16; }
    if(kind==0x624) p[11]=trial%6;
    if(kind==0x660 || kind==0x664) {
        U offset=kind==0x660?18:10;
        p[10]=trial%6; p[12]=trial%7; p[15]=trial%3; p[16]=trial%2; p[17]=0;
        p[0+offset]=trial%4; p[1+offset]=trial/4%4;
        U first=kind==0x660?trial%104+1200:trial%104;
        U second=trial%3?trial*17%22000:trial%104+1200;
        memcpy(p+offset+2,&first,4); memcpy(p+offset+6,&second,4);
        p[30]=trial%6; p[31]=0;
    }
    if(kind==0x121) {
        set(0x41a020,trial%4,2); set(0x417b9c,trial/4%3,2);
        set(0x4176c2,trial/12%5,1); set(0x417efe,trial/60%6,2);
        set(0x422592,trial/360%2,2);
    }
    if(kind==0x663) set(0x4176ac,trial%4,2);
    set(0x417974,trial%2,2); set(0x411c08,trial%3,4);
    set(0x422c56,trial%4,2);
    count=seen=0;
    memcpy(ram+PACKET,p,sizeof p);
    CHECK(process_frame(&state,p,sizeof p));
    emit(DISCARD_MESSAGE,PACKET,0,0,0);
#ifdef ARM_ORACLE
    ((void (*)(U))0x3f5c0)(PACKET);
#else
    cpu.pc=0x3f5c0; cpu.r[0]=PACKET; cpu.r[13]=STACK; cpu.r[14]=END;
    for(unsigned steps=0;cpu.pc!=END;steps++) {
        CHECK(!cpu.stop && steps<4000);
        U a=cpu.pc;
        if((a>=0x3f5c0 && a<0x3f5f4) || (a>=0x46480 && a<0x46d1c) ||
           (a>=0x4e43c && a<0x4edd4) || (a>=0x3e4b8 && a<0x3e51c) ||
           (a>=0x43c24 && a<0x43d20) || (a>=0x4e134 && a<0x4e27c) ||
           (a>=0x27dbc && a<0x28000)) { execute_one(&cpu); continue; }
        if(a==0xae510) {
            CHECK(cpu.r[2]==10 && cpu.r[0]>=STACK-100 && cpu.r[0]<STACK);
            memcpy(ram+cpu.r[0],ram+cpu.r[1],10);
        } else cpu.r[0]=compare(a,cpu.r[0],cpu.r[1],cpu.r[2],cpu.r[3]);
        cpu.pc=cpu.r[14];
    }
#endif
    CHECK(count==seen);
    check_range(0x400480,16); check_range(0x400870,256); check_range(0x400d80,16);
    check_range(0x401080,352); check_range(0x411c00,16); check_range(0x4176a0,600);
    check_range(0x417b90,16); check_range(0x417ef0,32); check_range(0x41802c,4);
    check_range(0x419ff0,64); check_range(0x41b250,32); check_range(0x422a24,4);
    check_range(0x422c50,208); check_range(0x42444c,4); check_range(0x425460,4);
}

int main(void)
{
#ifndef ARM_ORACLE
    load_constants(&cpu);
#endif
    memset(ram+0x400000,0,sizeof state.ram);
    state.service=emit; state.blocks=blocks; state.post=post;
    for(unsigned i=0;i<104;i++) {
        set(0x400068+4*i,0x10203040+i,4); set(0x400208+4*i,1200+i,4);
        if(i<51) set(0x4003a8+2*i,1200+i,2);
        if(i<44) set(0x4010c0+2*i,130+i,2);
    }
    set(0x42eb04,111,4); set(0x42eb08,222,4);
    static const U ids[]={0x100,0x101,0x102,0x103,0x104,0x105,0x106,0x107,0x108,0x109,0x10b,
        0x51e,0x51f,0x521,0x622,0x624,0x626,0x120,0x121,0x65e,0x660,0x662,0x663,0x664};
    for(trial=0;trial<2048;trial++)
        for(unsigned i=0;i<sizeof ids/sizeof *ids;i++) {
            kind=ids[i]; exercise(i<17?0x900:0x700);
        }
#ifdef ARM_ORACLE
    print("49152 MSGPROC events match stock ARM\ndone\n");
#else
    puts("49152 MSGPROC events match translated ARM");
#endif
    return 0;
}

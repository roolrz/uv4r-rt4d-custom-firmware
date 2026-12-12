#include "indicators.h"
#include "machine.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

enum { STATE=0x422cc0, STACK=0x600000, END=0x8000 };
static unsigned kind,trial,count,seen;
#ifdef ARM_ORACLE
#include "at_arm.h"
#else
static uint8_t ram[0x700000];
#define CHECK(e) do { if(!(e)) { fprintf(stderr,"%x %u %x line %d %s\n",kind,trial,cpu.pc,__LINE__,#e); exit(1); } } while(0)
#endif
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static struct Action { U target,a,b,c; } logbook[4];
static U emit(U target,U a,U b,U c,U d)
{
    (void)d;
    CHECK(count<4);
    logbook[count++]=(struct Action){target,a,b,c};
    return 0;
}
static U compare(U target,U a,U b,U c)
{
    CHECK(seen<count);
    struct Action e=logbook[seen++];
    CHECK(target==e.target && a==e.a);
    if(target==0xa1c48) CHECK(!b && read_mem(&cpu,c,4)==e.c);
    if(target==0x98e7c) CHECK(b==e.b && c==e.c);
    return 0;
}
#ifdef ARM_ORACLE
#define SERVICE(addr) U arm_service_##addr(U a,U b,U c) { cpu.pc=0x##addr; return compare(cpu.pc,a,b,c); }
SERVICE(a1c48) SERVICE(a1acc) SERVICE(a1be8) SERVICE(98f2c) SERVICE(98e7c) SERVICE(98ee0)
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
#endif

static void exercise(Indicators *state,U a,U b,U c)
{
    count=seen=0;
    CHECK(indicator_service(state,emit,kind,a,b,c));
#ifdef ARM_ORACLE
    ((void (*)(U,U,U))kind)(a,b,c);
#else
    cpu.pc=kind; cpu.r[0]=a; cpu.r[1]=b; cpu.r[2]=c;
    cpu.r[13]=STACK; cpu.r[14]=END;
    for(unsigned steps=0;cpu.pc!=END;steps++) {
        CHECK(!cpu.stop && steps<1000);
        switch(cpu.pc) {
        case 0xa1c48: case 0xa1acc: case 0xa1be8: case 0x98f2c: case 0x98e7c: case 0x98ee0:
            cpu.r[0]=compare(cpu.pc,cpu.r[0],cpu.r[1],cpu.r[2]);
            cpu.pc=cpu.r[14]; break;
        default: execute_one(&cpu);
        }
    }
#endif
    CHECK(seen==count && !memcmp(state,ram+STATE,sizeof *state));
}
int main(void)
{
    _Static_assert(sizeof(Indicators)==28,"indicator layout");
#ifndef ARM_ORACLE
    load_constants(&cpu);
#endif
    static const U entries[]={0x47b54,0x47be8,0x4833c,0x483a4,0x483cc,0x483f4,0x483f8,0x483fc,
        0x4841c,0x48438,0x4843c,0x4846c,0x48488,0x484a4,0x482bc};
    for(trial=0;trial<2048;trial++) {
        Indicators initial={{trial&1,(trial>>1)&1},{{(trial>>2)&1,321,654,0,0x111},
                                                      {(trial>>3)&1,789,432,0,0x222}}};
        for(unsigned k=0;k<sizeof entries/sizeof entries[0];k++) {
            Indicators state=initial;
            memcpy(ram+STATE,&initial,sizeof initial);
            kind=entries[k];
            exercise(&state,trial/16%4,trial%8==0?0:trial*73%4096,trial);
            kind=0x47b54;
            exercise(&state,0,0,0);
            exercise(&state,0,0,0);
        }
    }
#ifdef ARM_ORACLE
    print("92160 indicator and pulse steps match stock ARM\ndone\n");
#else
    puts("92160 indicator and pulse steps match translated ARM");
#endif
    return 0;
}

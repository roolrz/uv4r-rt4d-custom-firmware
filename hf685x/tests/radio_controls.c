#include "radio_controls.h"
#include "machine.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

enum { STACK=0x600000, END=0x8000 };
static unsigned kind,trial,count,seen;
#ifdef ARM_ORACLE
#include "at_arm.h"
#else
static uint8_t ram[0x810000];
#define CHECK(e) do { if(!(e)) { fprintf(stderr,"%x %u %x line %d %s\n",kind,trial,cpu.pc,__LINE__,#e); exit(1); } } while(0)
#endif
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static struct Action { U target,a,b,c; } logbook[32];
static U emit(U target,U a,U b,U c,U d)
{
    (void)d;
    CHECK(count<32);
    logbook[count++]=(struct Action){target,a,b,c};
    return target==0x40678 && (trial&1);
}
static U compare(U target,U a,U b,U c)
{
    (void)c;
    CHECK(seen<count);
    struct Action e=logbook[seen++];
    CHECK(target==e.target);
    if(target!=0x48a8c && target!=0x48a04 && target!=0x48740) CHECK(a==e.a);
    if(target==0x9edb8 || target==0x47ef0 || target==0x47e00 || target==0x47d80) CHECK(b==e.b);
    return target==0x40678 && (trial&1);
}
#ifdef ARM_ORACLE
#define SERVICE(addr) U arm_service_##addr(U a,U b,U c) { cpu.pc=0x##addr; return compare(cpu.pc,a,b,c); }
SERVICE(9edb8) SERVICE(9ef18) SERVICE(47e00) SERVICE(47ef0) SERVICE(47d80) SERVICE(47cb4) SERVICE(48a8c) SERVICE(48a04) SERVICE(48740) SERVICE(40678) SERVICE(a03e8)
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
#endif

static U random_word(void)
{
    static U seed=1601;
    seed=seed*1664525+1013904223;
    return seed;
}

static void sync_fields(RadioControls *s,int init)
{
#ifdef ARM_ORACLE
#define ADDRESS(n) ((uint8_t *)(n))
#else
#define ADDRESS(n) (ram+(n))
#endif
#define FIELD(name,n) do { if(init) memcpy(ADDRESS(n),&s->name,sizeof s->name); \
    else CHECK(!memcmp(ADDRESS(n),&s->name,sizeof s->name)); } while(0)
    FIELD(tx,0x422d14); FIELD(rx,0x422d18); FIELD(flags,0x417954); FIELD(started,0x417958);
    FIELD(trim,0x422d2c); FIELD(common,0x422d2e); FIELD(extra,0x422d30);
    FIELD(power,0x422d34); FIELD(width,0x422d38);
    FIELD(control,0x422d42); FIELD(gain,0x422d46); FIELD(option,0x41dd7c);
    FIELD(variant,0x4176c2); FIELD(base,0x400424); FIELD(lock,0x41796c);
    FIELD(digital,0x417976); FIELD(registers,0x417978);
    FIELD(script[0],0x400adc); FIELD(script[1],0x400b40); FIELD(script[2],0x400c08);
#undef FIELD
#undef ADDRESS
}

static void exercise(RadioControls *s,U a,U b)
{
    count=seen=0;
    CHECK(radio_control(s,emit,kind,a,b));
#ifdef ARM_ORACLE
    ((void (*)(U,U))kind)(a,b);
#else
    cpu.pc=kind; cpu.r[0]=a; cpu.r[1]=b;
    cpu.r[13]=STACK; cpu.r[14]=END;
    for(unsigned steps=0;cpu.pc!=END;steps++) {
        CHECK(!cpu.stop && steps<1000);
        switch(cpu.pc) {
        case 0x9edb8: case 0x9ef18: case 0x47e00: case 0x47ef0: case 0x47d80: case 0x47cb4: case 0x48a8c: case 0x48a04: case 0x48740: case 0x40678: case 0xa03e8:
            cpu.r[0]=compare(cpu.pc,cpu.r[0],cpu.r[1],cpu.r[2]);
            cpu.pc=cpu.r[14]; break;
        default: execute_one(&cpu);
        }
    }
#endif
    CHECK(seen==count);
    sync_fields(s,0);
}

int main(void)
{
#ifndef ARM_ORACLE
    load_constants(&cpu);
#endif
    static const U entries[]={0x48544,0x48564,0x83574,0x4970c,0x49710,0x49710,0x49728,
        0x49510,0x49580,0x495d8,0x49660,0x49ba8,0x4ca18,0x4c8a8,0x4ad64};
    for(trial=0;trial<4096;trial++) {
        RadioControls s={.variant=trial%6,.base=trial,.flags=random_word(),.lock={11,22},
            .control=random_word(),.gain=random_word(),.power=random_word()};
        for(unsigned i=0;i<15;i++) s.registers[i]=random_word();
        for(unsigned j=0;j<3;j++) {
            for(unsigned i=0;i<25;i++) {
                s.script[j][i][0]=i%4==2?256:i+32*j;
                s.script[j][i][1]=random_word();
            }
            s.script[j][(trial+j)%25][0]=512;
        }
        sync_fields(&s,1);
        for(unsigned k=0;k<sizeof entries/sizeof entries[0];k++) {
            kind=entries[k];
            U a=random_word()&65535,b=1+trial/7%2;
            if(kind==0x49710) { b=k==4?2:1; if(trial%3) a=trial%1024; }
            if(kind==0x49510 || kind==0x49580) a=trial%2?random_word():145000000+trial*100000;
            if(kind==0x49ba8) a=trial/5%2?1:3;
            exercise(&s,a,b);
        }
    }
#ifdef ARM_ORACLE
    print("61440 radio control steps match stock ARM\ndone\n");
#else
    puts("61440 radio control steps match translated ARM");
#endif
    return 0;
}

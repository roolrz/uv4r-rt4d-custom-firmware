#include "audio_controls.h"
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
    CHECK(target==e.target);
    if(target!=0x999d0 && target!=0x997d0 && target!=0x999b8) {
        CHECK(a==e.a);
        if(target!=0x9e818) CHECK(b==e.b);
        if(target==0x9e8fc) CHECK(read_mem(&cpu,c,4)==e.c);
    }
    (void)c;
    return 0;
}
#ifdef ARM_ORACLE
#define SERVICE(addr) U arm_service_##addr(U a,U b,U c) { cpu.pc=0x##addr; return compare(cpu.pc,a,b,c); }
SERVICE(997d0) SERVICE(999b8) SERVICE(9e748) SERVICE(9e8fc) SERVICE(9e924) SERVICE(9e818) SERVICE(9f050) SERVICE(a8ae8) SERVICE(493c8) SERVICE(49454) SERVICE(999d0)
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
#endif

static U random_word(void)
{
    static U seed=1601;
    seed=seed*1664525+1013904223;
    return seed;
}

static void sync_fields(AudioControls *s,int init)
{
#ifdef ARM_ORACLE
#define ADDRESS(n) ((uint8_t *)(n))
#else
#define ADDRESS(n) (ram+(n))
#endif
#define FIELD(name,n) do { if(init) memcpy(ADDRESS(n),&s->name,sizeof s->name); \
    else CHECK(!memcmp(ADDRESS(n),&s->name,sizeof s->name)); } while(0)
    if(init) write_mem(&cpu,0x422c70,0x510000,4);
    FIELD(stream,0x510000); FIELD(position,0x4176bc); FIELD(opened,0x4178f0);
    FIELD(finished,0x4178f1); FIELD(playing,0x4178f2); FIELD(submode,0x42259c);
    FIELD(gate,0x422c4c); FIELD(flags,0x422c56); FIELD(aux_flags,0x422c6c);
    FIELD(mode,0x4176ac); FIELD(output,0x422c64); FIELD(pending,0x401854);
    FIELD(levels,0x422c74); FIELD(preset,0x4178f3); FIELD(codec,0x425864);
    FIELD(blocked,0x417655); FIELD(phase,0x42dbb8); FIELD(variant,0x4176c2);
    FIELD(rx_level,0x802b1c); FIELD(rx_gain,0x80008c);
    FIELD(tx_level,0x802b10); FIELD(tx_gain,0x802b34);
#undef FIELD
#undef ADDRESS
}

static void exercise(AudioControls *s,U a,U b)
{
    count=seen=0;
    CHECK(audio_control(s,emit,kind,a,b));
#ifdef ARM_ORACLE
    ((void (*)(U,U))kind)(a,b);
#else
    cpu.pc=kind; cpu.r[0]=a; cpu.r[1]=b;
    cpu.r[13]=STACK; cpu.r[14]=END;
    for(unsigned steps=0;cpu.pc!=END;steps++) {
        CHECK(!cpu.stop && steps<1000);
        switch(cpu.pc) {
        case 0x997d0: case 0x999b8: case 0x9e748: case 0x9e8fc: case 0x9e924: case 0x9e818: case 0x9f050: case 0xa8ae8: case 0x493c8: case 0x49454: case 0x999d0:
            cpu.r[0]=compare(cpu.pc,cpu.r[0],cpu.r[1],cpu.r[2]);
            cpu.pc=cpu.r[14]; break;
        case 0xae510:
            CHECK(cpu.r[2]<=35 && cpu.r[0]>=STACK-160 && cpu.r[0]<STACK);
            memcpy(ram+cpu.r[0],ram+cpu.r[1],cpu.r[2]);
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
    static const U entries[]={0x46f94,0x46fa8,0x46fbc,0x46fc0,0x46fd4,0x46fe8,0x4700c,
        0x4703c,0x4708c,0x470dc,0x47118,0x47168,0x47230,0x47244,0x47258,0x4726c,
        0x47280,0x47318,0x473b0,0x474b0,0x47610,0x47aa4,0x47ac8,0x47af0,0x47b20,0x47d80,0x5ad70,0x4764c};
    for(trial=0;trial<4096;trial++) {
        AudioControls s={.rx_table=ram+0xb8ee4,.tx_table=ram+0xb8f48};
        for(unsigned i=0;i<sizeof s.levels;i++) s.levels[i]=random_word()>>24;
        for(unsigned i=0;i<sizeof s.codec;i++) s.codec[i]=random_word()>>24;
        for(unsigned i=0;i<16;i++) for(unsigned j=0;j<6;j++) s.preset[i][j]=random_word()>>24;
        s.rx_level=random_word(); s.rx_gain=random_word();
        s.tx_level=random_word(); s.tx_gain=random_word();
        s.flags=random_word(); s.aux_flags=random_word();
        s.mode=trial%9-1; s.variant=trial/13%6;
        s.blocked=trial/17%4; s.phase=trial/7%3+2;
        for(unsigned i=0;i<4;i++) s.gate[i]=(trial>>i)&1;
        s.stream.input=0x111; s.stream.output=0x222; s.stream.format=trial;
        s.opened=trial%2; s.playing=trial/2%2; s.submode=trial/33%4;
        s.position=s.stream.cursor[0]=s.stream.cursor[1]=trial;
        sync_fields(&s,1);
        for(unsigned k=0;k<sizeof entries/sizeof entries[0];k++) {
            kind=entries[(k+trial)%28];
            U a=trial%64,b=trial/64;
            if(kind==0x47d80) a=trial%256;
            if(kind==0x5ad70) a=trial%512;
            exercise(&s,a,b);
        }
    }
#ifdef ARM_ORACLE
    print("114688 audio control steps match stock ARM\ndone\n");
#else
    puts("114688 audio control steps match translated ARM");
#endif
    return 0;
}

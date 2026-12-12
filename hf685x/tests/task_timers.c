#include "task_timers.h"
#include "machine.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

enum {  STACK=0x600000, END=0x8000 };
static unsigned kind,trial,count,seen;
#ifdef ARM_ORACLE
#include "at_arm.h"
#else
static uint8_t ram[0x700000];
#define CHECK(e) do { if(!(e)) { fprintf(stderr,"%x %u %x line %d %s\n",kind,trial,cpu.pc,__LINE__,#e); exit(1); } } while(0)
#endif
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static TaskTimers timers;
static struct Action { U fn,a,b,c,d,result; } effects[24];
static uint16_t packet[6];
static U pending;
static U emit(U fn,U a,U b,U c,U d)
{
    CHECK(count<24);
    U value=fn==0x9ed4c?a:fn==0xa1a48?0x20000+b:fn==0xa1c48 && b==1?trial+9:0;
    effects[count++]=(struct Action){fn,a,b,c,d,value};
    return value;
}

static void post(U queue,const uint16_t msg[6])
{
    CHECK(!pending);
    pending=queue;
    memcpy(packet,msg,sizeof packet);
}

static U compare(U fn,U a,U b,U c,U d,U e)
{
    if(fn==0xa15e8) return timers.current;
    if(fn==0xa09fc) { CHECK(a==12); return 0x500000; }
    if(fn==0x9f73c && pending) {
        CHECK(a==pending && c==4 && read_mem(&cpu,b,4)==0x500000);
        CHECK(!memcmp(ram+0x500000,packet,sizeof packet));
        pending=0;
        return 0;
    }
    CHECK(seen<count);
    struct Action x=effects[seen++];
    CHECK(fn==x.fn);
    if(fn==0x9f73c) {
        CHECK(x.a==a && x.b==read_mem(&cpu,b,4) && c==4 && x.c==c);
    } else if(fn==0xa1a48) {
        CHECK(a==0xd3299 && b==x.a && c==x.b && d==x.c && e==x.d);
    } else {
        CHECK(a==x.a);
        if(fn==0x9edb8 || fn==0x9ed4c || fn==0xa1c48) CHECK(b==x.b);
        if(fn==0xa1c48 && b==0) CHECK(read_mem(&cpu,c,4)==x.c);
        if(fn==0xa1c48 && b==1) write_mem(&cpu,c,x.result,4);
    }
    return x.result;
}
#ifdef ARM_ORACLE
#define SERVICE(addr) U arm_service_##addr(U a,U b,U c,U d,U e) { \
    cpu.pc=0x##addr; return compare(cpu.pc,a,b,c,d,e); }
SERVICE(9ed4c) SERVICE(9edb8) SERVICE(9ef18) SERVICE(a1a48) SERVICE(a1c48)
SERVICE(a1acc) SERVICE(a1a9c) SERVICE(a15e8) SERVICE(9f73c) SERVICE(a09fc) SERVICE(a1a18)
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
#endif

static void exercise(U entry,U a,U b,U c,U d)
{
    kind=entry; count=seen=0;
    U model=0;
    if(entry==0x7f290) {
        U thread[9],queue[9];
        for(unsigned i=0;i<9;i++) {
            thread[i]=0x9000+16*i; queue[i]=0x2000+32*i;
        }
        memcpy(ram+0x42eb04,thread,36);
        memcpy(ram+0x42ed28,queue,36);
        task_timers_init(&timers,emit,thread,queue);
        timers.post=post;
    } else model=task_timer(&timers,entry,a,b,c,d);
#ifdef ARM_ORACLE
    U stock=((U (*)(U,U,U,U))entry)(a,b,c,d);
#else
    cpu.pc=entry; cpu.r[0]=a; cpu.r[1]=b; cpu.r[2]=c; cpu.r[3]=d;
    cpu.r[13]=STACK; cpu.r[14]=END;
    for(unsigned steps=0;cpu.pc!=END;steps++) {
        CHECK(!cpu.stop && steps<6000);
        if(cpu.pc>=0x7eb24 && cpu.pc<0x7fbe8) execute_one(&cpu);
        else {
            cpu.r[0]=compare(cpu.pc,cpu.r[0],cpu.r[1],cpu.r[2],cpu.r[3],read_mem(&cpu,cpu.r[13],4));
            cpu.pc=cpu.r[14];
        }
    }
    U stock=cpu.r[0];
#endif
    if(entry==0x7f3ec || entry==0x7f558 || (entry==0x7f7b4 && b)) CHECK(stock==model);
    CHECK(seen==count && !pending);
    CHECK(!memcmp(ram+0x41b928,timers.nodes,sizeof timers.nodes));
    CHECK(!memcmp(ram+0x41dd28,&timers.tail,36));
    CHECK(!memcmp(ram+0x41dd4c,&timers.head,36));
    CHECK(!memcmp(ram+0x42f884,timers.owner,sizeof timers.owner));
    CHECK(!memcmp(ram+0x42f8cc,&timers.pool,sizeof timers.pool));
    CHECK(read_mem(&cpu,0x41dd70,4)==timers.lock);
}

int main(void)
{
#ifndef ARM_ORACLE
    load_constants(&cpu);
#endif
    exercise(0x7f290,0,0,0,0);
    for(trial=0;trial<207;trial++) {
        U owner=trial%9,slot=trial/9;
        exercise(0x7f7b4,slot,trial+1,timers.owner[owner].thread,0);
    }
    for(trial=0;trial<1024;trial++) {
        unsigned thread=trial%10==9?77:timers.owner[trial%10].thread;
        exercise(0x7eb60,trial,0x500000+trial*4,trial+1,thread);
    }
    U seed=12345;
    for(trial=0;trial<16384;trial++) {
        seed=seed*1664525+1013904223;
        U owner=(seed>>12)%9,slot=(seed>>4)%23,delay=seed>>5;
        U thread=timers.current=timers.owner[owner].thread;
        switch(seed%16) {
        case 0: case 1: case 2: exercise(0x7f938,slot,thread,0,0); break;
        case 3: case 4: exercise(0x7f3ec,slot,thread,0,0); break;
        case 5: case 6: case 7: exercise(TIMER_DELIVERED,200+slot,0,0,0); break;
        case 8: exercise(0x7f558,slot,delay,1,owner); break;
        case 9: exercise(0x7f7b4,slot,0,thread,0); break;
        case 10: exercise(0x7f0cc,slot+(owner<<8),0,0,0); break;
        case 11: exercise(0x7fbb8,thread,0,delay,0); break;
        case 12: exercise(0x7fbe4,thread,0,0,0); break;
        default: exercise(0x7f7b4,slot,delay,thread,0); break;
        }
    }
#ifdef ARM_ORACLE
    print("17616 task timer and queue steps match stock ARM\ndone\n");
#else
    puts("17616 task timer and queue steps match translated ARM");
#endif
    return 0;
}

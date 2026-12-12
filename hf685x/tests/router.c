#include "machine.h"
#include "router.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PACKET=0x500000, STACK=0x600000, END=0x8000, HEAP=0x510000 };
static uint8_t ram[0x700000];
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static struct Effect { U fn,args[4]; } effects[12];
static U count,seen,worker,event,outer,variant,tests,query;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"worker %u event %x outer %x variant %u pc %x at %x call %u/%u line %d: %s\n",worker,event,outer,variant,cpu.pc,cpu.site,seen,count,__LINE__,#x); exit(1); } } while(0)

static U record(U fn,U a,U b,U c,U d)
{
    CHECK(count<12);
    effects[count++]=(struct Effect){fn,{a,b,c,d}};
    return fn==0x57d74 ? query : 0;
}

static void memory(Router *s,int init)
{
#define F(field,address) do { if(init) write_mem(&cpu,address,s->field,sizeof s->field); \
    else CHECK(read_mem(&cpu,address,sizeof s->field)==s->field); } while(0)
    F(phase,0x422035); F(ccl_period,0x4224a6); F(ccl_thread,0x42eb08); F(key_thread,0x42eb20);
    static const U timers[]={0x42244b,0x42244a,0x4224a9,0x422466,0x4224b4,0x4224b9};
    for(U i=0;i<6;i++) F(ccl_timer[i],timers[i]);
    for(U i=0;i<4;i++) F(saved[i],0x42244d+i*4);
    for(U i=0;i<23;i++) F(timer[i],0x42dcd7+i);
    F(timer_mode,0x42dcf4); F(delay,0x4013ca); F(ready_a,0x41b71e); F(ready_b,0x42e1b0);
    F(busy_ticks,0x41b6d8); F(scan,0x42ea99); F(inhibit,0x4257b5); F(activity,0x42dcfc);
    F(waiting,0x42dcd4); F(sleep_flags,0x4013c8); F(mode,0x4257e8); F(status,0x425845);
    F(channel_update,0x425838); F(auxiliary,0x4176a9); F(pending,0x41b6d2);
    F(module,0x42dbb8); F(reset,0x42591c); F(guard,0x42e660); F(selector,0x42e65d);
    F(key_down,0x4176c0); F(special,0x41b6c9); F(call_phase,0x41b6ca); F(secondary_status,0x41b6fb);
#undef F
}

static void compare(void)
{
    CHECK(seen<count);
    struct Effect *e=effects+seen++;
    if(e->fn!=cpu.pc) fprintf(stderr,"expected %x\n",e->fn);
    CHECK(e->fn==cpu.pc);
    if(cpu.pc==0x7eb60) {
        U data[]={1024,256,2,0xe24,2,e->args[1],65535};
        for(U i=0;i<7;i++) CHECK(read_mem(&cpu,HEAP+2*i,2)==data[i]);
        e->args[1]=HEAP;
    }
    for(U i=0;i<4;i++) if(e->args[i] || (i==0 && cpu.pc==0x65ed8)) {
        if(cpu.r[i]!=e->args[i]) fprintf(stderr,"r%u expected %x got %x\n",i,e->args[i],cpu.r[i]);
        CHECK(cpu.r[i]==e->args[i]);
    }
    cpu.r[0]=cpu.pc==0x57d74 ? query : 0;
}

static void run(enum Worker w,U envelope,U type,U id,U v)
{
    static const U entries[]={0x70eb8,0x3b248,0x8598c,0x4d9d4,0x3f5c0};
    count=seen=0; worker=w; event=id; outer=envelope; variant=v; query=v&1;
    Router s={.service=record,.phase=v%8,.ccl_period=123,.ccl_thread=234,.key_thread=345,
        .saved={12,23,34,45},.timer_mode=v%3,.delay=876,.ready_a=128,.ready_b=64,
        .busy_ticks=v,.scan=(v>>5)&1,.inhibit=(v>>4)&1,.activity=(v>>3)&1,.waiting=(v>>6)&1,
        .sleep_flags=(v>>2)&1,.mode=(v>>1)%4,.status=v%6,.channel_update=8,.auxiliary=2,
        .pending=(v>>2)%3,.module=9,.reset=v%11,.guard=(v>>1)&1,.selector=42,
        .key_down=1,.special=1,.call_phase=v%4,.secondary_status=v%5};
    memset(s.ccl_timer,v<8 ? 1 : v/8%3,6);
    memset(s.timer,v<8 ? 1 : v/8%3,23);
    memory(&s,1);
    write_mem(&cpu,PACKET,type,2);
    write_mem(&cpu,PACKET+4,type,2);
    write_mem(&cpu,PACKET+6,id,2);
    write_mem(&cpu,PACKET+10,type,2);
    write_mem(&cpu,PACKET+12,id,2);
    route_worker(&s,w,envelope,PACKET,type,id,42);
    cpu.pc=entries[w]; cpu.r[13]=STACK; cpu.r[14]=END;
    cpu.r[0]=w==APP || w==MSGPROC ? PACKET : envelope;
    cpu.r[1]=PACKET; cpu.r[2]=42;
    for(U steps=0;cpu.pc!=END;steps++) {
        CHECK(!cpu.stop && steps<500);
        U p=cpu.pc;
        if((p>=0x3aa4c && p<0x3b2fc) || (p>=0x6ef6c && p<0x71038) ||
           (p>=0x8598c && p<0x85b08) || (p>=0x4d944 && p<0x4db50) ||
           (p>=0x3f5c0 && p<0x3f5f4)) { execute_one(&cpu); continue; }
        if(p==0x40678) cpu.r[0]=0;
        else if(p==0xa09fc) { CHECK(cpu.r[0]==14); cpu.r[0]=HEAP; }
        else if(p==0xae76c) memset(ram+HEAP,0,14);
        else compare();
        cpu.pc=cpu.r[14];
    }
    CHECK(!cpu.stop && count==seen && cpu.r[13]==STACK);
    memory(&s,0);
    tests++;
}

int main(void)
{
    load_constants(&cpu);
    for(U id=0;id<=65535;id++) {
        for(U phase=1;phase<=5;phase++) run(CCL,0,1,id,phase);
        run(CCL,0,2,id,0);
        for(U type=1;type<=3;type++) run(SP,0,type,id,1);
        run(SP,0,10,id,1);
        run(APP,0,0,id,0);
        run(MSGPROC,0,id,0,0);
        for(U key=0;key<=11;key++) run(KEY,0xe17,key,id,0);
        run(SP,id,2,0x1111,1);
        run(CCL,id,1,0x110,1);
    }
    for(U v=0;v<256;v++) {
        for(U timer=199;timer<=230;timer++) {
            run(SP,timer,2,0x128f,v);
            run(CCL,timer,1,0x110,v);
        }
        for(U id=0;id<=0x1300;id++) run(SP,0,2,id,v);
        run(CCL,0,1,0x1000,v);
        run(CCL,0,1,0x4e7,v);
        run(CCL,0,1,0x4e9,v);
    }
    printf("Worker dispatch: %u cases matched translated ARM\n",tests);
}

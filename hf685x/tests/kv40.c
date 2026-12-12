#include "machine.h"
#include "kv40.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { BASE=0x20000, POS=BASE+16, KEY=0x500000, VALUE=0x501000, SECTOR=0x502000,
       ENTRY=0x503000, STACK=0x600000, END=0x8000 };
#ifdef ARM_ORACLE
#include "at_arm.h"
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
#else
static uint8_t ram[0x700000];
#define CHECK(x) do { if(!(x)){fprintf(stderr,"op %u trial %u pc %x line %d %s\n",kind,trial,cpu.pc,__LINE__,#x);exit(1);} } while(0)
#endif
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static unsigned kind,trial,fail_at;
typedef struct {
    uint8_t disk[4096];
    U events[16][3],count,writes;
} Fixture;
static Fixture local,stock;
static void event(Fixture *f,U type,U a,U b)
{
    CHECK(f->count<16);
    U *p=f->events[f->count++];
    p[0]=type; p[1]=a; p[2]=b;
}
static int program(void *ctx,U offset,const uint8_t *data,U n)
{
    Fixture *f=ctx;
    CHECK(n<=4096 && offset-BASE<=4096-n);
    event(f,1,offset,n);
    if(++f->writes==fail_at) return 5;
    for(U i=0;i<n;i++) f->disk[offset-BASE+i]&=data[i];
    return 0;
}
static uint8_t flag(void *ctx,U pos)
{
    Fixture *f=ctx;
    CHECK(pos==BASE+1);
    event(f,2,pos,1);
    return f->disk[1];
}
static void boundary(void *ctx,U base,U end) { event(ctx,3,base,end); }
static void cache(void *ctx,const char *name,U pos)
{
    CHECK(!strcmp(name,(char *)ram+KEY));
    event(ctx,4,strlen(name),pos);
}
static U reserve(void *ctx,U n)
{
    event(ctx,5,n,0);
    return trial%11 ? POS : UINT32_MAX;
}
static U find(void *ctx,const char *name)
{
    CHECK(!strcmp(name,(char *)ram+KEY));
    event(ctx,6,0,0);
    return trial%5 ? POS : UINT32_MAX;
}
U arm_service_9dcf8(U addr,U data,U n) { return program(&stock,addr,ram+data,n); }
U arm_service_9dc68(U addr,U out,U n)
{
    CHECK(n==1);
    ram[out]=flag(&stock,addr);
    return 0;
}
void arm_service_9c32c(U base,U end) { boundary(&stock,base,end); }
void arm_service_9c41c(U name,U n,U pos)
{
    CHECK(n==strlen((char *)ram+name));
    cache(&stock,(char *)ram+name,pos);
}
U arm_service_9d088(U sector,U n) { CHECK(sector==SECTOR); return reserve(&stock,n); }
U arm_service_9c870(U name,U entry)
{
    U pos=find(&stock,(char *)ram+name);
    write_mem(&cpu,entry+48,pos,4);
    return pos!=UINT32_MAX;
}
void arm_service_9dd34(void) {}

static int run(U entry,U a,U b,U c,U d)
{
    cpu.pc=entry;
#ifdef ARM_ORACLE
    return ((int (*)(U,U,U,U))entry)(a,b,c,d);
#else
    U *r=cpu.r;
    r[0]=a; r[1]=b; r[2]=c; r[3]=d; r[13]=STACK; r[14]=END;
    for(U i=0;cpu.pc!=END;i++) {
        U pc=cpu.pc;
        CHECK(!cpu.stop && i<100000);
        switch(pc) {
        case 0x9dcf8: r[0]=arm_service_9dcf8(r[0],r[1],r[2]); break;
        case 0x9dc68: r[0]=arm_service_9dc68(r[0],r[1],r[2]); break;
        case 0x9c32c: arm_service_9c32c(r[0],r[1]); break;
        case 0x9c41c: arm_service_9c41c(r[0],r[1],r[2]); break;
        case 0x9d088: r[0]=arm_service_9d088(r[0],r[1]); break;
        case 0x9c870: r[0]=arm_service_9c870(r[0],r[1]); break;
        case 0x9dd34: break;
        case 0xafe2c: r[0]=strlen((char *)ram+r[0]); break;
        case 0xae76c: memset(ram+r[0],r[1],r[2]); break;
        default: execute_one(&cpu); continue;
        }
        cpu.pc=r[14];
    }
    CHECK(r[13]==STACK);
    return (int)r[0];
#endif
}
int main(void)
{
#ifndef ARM_ORACLE
    load_constants(&cpu);
#endif
    for(U i=0;i<4096;i++) ram[VALUE+i]=(uint8_t)(31*i+11);
    for(kind=0;kind<3;kind++) for(trial=0;trial<4096;trial++) {
        memset(&local,0,sizeof local);
        memset(local.disk,255,sizeof local.disk);
        local.disk[1]=(uint8_t)trial;
        stock=local;
        unsigned len=trial%34;
        memset(ram+KEY,'A',len); ram[KEY+len]=0;
        char *key=(char *)ram+KEY;
        unsigned n=trial%37==0 ? 4056-len : trial%41==0 ? 4057-len : trial%257;
        unsigned bytes=n+len+24;
        fail_at=(trial/13)%9;
        KvSector s={.context=&local,.base=BASE,.state=trial/7%4,
            .free_bytes=bytes+(trial/3)%110,.end=trial%3 ? POS : UINT32_MAX,
            .replacing=trial/3%2,.cache=cache,.boundary=boundary,.write=program,
            .read_flag=flag,.reserve=reserve,.find=find};
        ram[SECTOR+1]=s.state;
        write_mem(&cpu,SECTOR+4,BASE,4);
        write_mem(&cpu,SECTOR+16,s.free_bytes,4);
        write_mem(&cpu,SECTOR+20,s.end,4);
        write_mem(&cpu,ENTRY+48,POS,4);
        ram[0x4209fc]=0;
        ram[0x4209ff]=s.replacing;
        int expected,actual;
        if(!kind) {
            actual=kv_append(&s,key,ram+VALUE,n);
            expected=run(0x9d0e0,SECTOR,KEY,VALUE,n);
        } else {
            actual=kv_retire(&s,key,s.end,kind==2);
            expected=run(0x9c980,KEY,s.end==POS ? ENTRY : 0,kind==2,0);
        }
        CHECK(actual==expected);
        CHECK(s.collect==ram[0x4209fc] && s.replacing==ram[0x4209ff]);
        CHECK(!memcmp(&stock,&local,sizeof local));
    }
#ifdef ARM_ORACLE
    print("12288 KV40 record cases match stock ARM\ndone\n");
#else
    puts("12288 KV40 record cases match translated ARM");
#endif
    return 0;
}

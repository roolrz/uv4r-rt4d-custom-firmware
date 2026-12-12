#include "machine.h"
#include "nv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { NAME=0x500000, INPUT=0x501000, HEAP=0x502000, STACK=0x600000, END=0x8000 };
#ifdef ARM_ORACLE
#include "at_arm.h"
#define kind key
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
#else
static uint8_t ram[0x700000];
#endif
static uint8_t scratch[1100],data[1100],previous[1100];
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static unsigned trial,count,seen,size,key;
static char name[40];
#ifndef ARM_ORACLE
#define CHECK(x) do { if(!(x)){fprintf(stderr,"trial %u key %u pc %x line %d %s\n",trial,key,cpu.pc,__LINE__,#x);exit(1);} } while(0)
#endif
static struct Effect { U fn,n; } logbook[24];
static void record(U fn,U n)
{
    CHECK(count<24);
    logbook[count++]=(struct Effect){fn,n};
}
static void lock(void *ctx,int enter)
{
    (void)ctx;
    record(enter ? 0x9dd18 : 0x9dd28,0);
}
static U stored_size(void) { return trial%5==0 ? size/2 : size; }
static int lookup(void *ctx,const char *keyname,U *offset,U *length)
{
    (void)ctx;
    CHECK(!strcmp(name,keyname));
    record(0x9c870,0);
    *offset=321;
    *length=stored_size();
    return trial&1;
}
static void read_value(void *ctx,U offset,uint8_t *out,U n)
{
    (void)ctx;
    CHECK(offset==321 && n<=sizeof previous);
    record(0x9dc68,n);
    memcpy(out,previous,n);
}
static int reserve(void *ctx,U n)
{
    (void)ctx;
    record(0x9d088,n);
    return trial%11 ? 0 : -1;
}
static int retire(void *ctx,const char *keyname,int final)
{
    (void)ctx;
    CHECK(!strcmp(name,keyname));
    record(0x9c980,final);
    return trial%13==0 ? 5 : 0;
}
static int append(void *ctx,const char *keyname,const uint8_t *p,U n)
{
    (void)ctx;
    CHECK(!strcmp(name,keyname) && n==size && !memcmp(p,data,n));
    record(0x9d0e0,n);
    return trial%7==0 ? 3 : 0;
}
static void compact(void *ctx) { (void)ctx; record(0x9d00c,0); }
static void effect(U fn,U n)
{
    CHECK(seen<count && logbook[seen].fn==fn && logbook[seen].n==n);
    seen++;
}

#ifdef ARM_ORACLE
int arm_service_af990(char *out,const char *fmt,U value)
{
    CHECK(!strcmp(fmt,"%d") && value<32);
    if(value>=10) *out++='0'+value/10;
    *out++='0'+value%10;
    *out=0;
    return 1+(value>=10);
}
U arm_service_a09fc(U n) { CHECK(n==size); return HEAP; }
void arm_service_a0a6c(U p) { CHECK(p==HEAP); }
void arm_service_9dd34(void) {}
void arm_service_9dd18(void) { effect(0x9dd18,0); }
void arm_service_9dd28(void) { effect(0x9dd28,0); }
void arm_service_9d00c(void) { effect(0x9d00c,0); }
U arm_service_9c870(const char *k,U p)
{
    CHECK(!strcmp(name,k));
    effect(0x9c870,0);
    *(U *)(p+12)=stored_size();
    *(U *)(p+52)=321;
    return trial&1;
}
void arm_service_9dc68(U offset,void *out,U n)
{
    CHECK(offset==321 && n<=size);
    effect(0x9dc68,n);
    memcpy(out,previous,n);
}
int arm_service_9d088(U ctx,U n)
{
    (void)ctx;
    effect(0x9d088,n);
    return trial%11 ? 0 : -1;
}
int arm_service_9c980(const char *k,U ctx,U final)
{
    (void)ctx;
    CHECK(!strcmp(name,k));
    effect(0x9c980,final);
    return trial%13==0 ? 5 : 0;
}
int arm_service_9d0e0(U ctx,const char *k,U p,U n)
{
    (void)ctx;
    CHECK(!strcmp(name,k) && p==INPUT && n==size && !memcmp(ram+p,data,n));
    effect(0x9d0e0,n);
    return trial%7==0 ? 3 : 0;
}
static int execute(U entry,U a,U b,U c)
{
    cpu.pc=entry;
    return ((int (*)(U,U,U))entry)(a,b,c);
}
#else
static int execute(U entry,U a,U b,U c)
{
    U *r=cpu.r;
    r[0]=a; r[1]=b; r[2]=c; r[13]=STACK; r[14]=END; cpu.pc=entry;
    for(U i=0;cpu.pc!=END;i++) {
        U pc=cpu.pc;
        CHECK(!cpu.stop && i<25000);
        if((pc>=0x83ea8 && pc<0x84094) || (pc>=0x84104 && pc<0x8429c) ||
           (pc>=0x9d794 && pc<0x9d944)) { execute_one(&cpu); continue; }
        switch(pc) {
        case 0xafcfc: strcpy((char*)ram+r[0],(char*)ram+r[1]); break;
        case 0xafadc: strcat((char*)ram+r[0],(char*)ram+r[1]); break;
        case 0xaf990:
            CHECK(!strcmp((char*)ram+r[1],"%d"));
            snprintf((char*)ram+r[0],12,"%u",r[2]); break;
        case 0xafe2c: r[0]=strlen((char*)ram+r[0]); break;
        case 0xae76c: CHECK(r[2]==40); memset(ram+r[0],r[1],r[2]); break;
        case 0xa09fc: CHECK(r[0]==size); r[0]=HEAP; break;
        case 0xa0a6c: CHECK(r[0]==HEAP); break;
        case 0x9dd34: break;
        case 0x9dd18: case 0x9dd28: case 0x9d00c: effect(pc,0); break;
        case 0x9c870:
            CHECK(!strcmp(name,(char*)ram+r[0]));
            effect(pc,0);
            write_mem(&cpu,r[1]+12,stored_size(),4);
            write_mem(&cpu,r[1]+52,321,4);
            r[0]=trial&1; break;
        case 0x9dc68:
            effect(pc,r[2]); CHECK(r[0]==321 && r[2]<=size);
            memcpy(ram+r[1],previous,r[2]); break;
        case 0x9d088: effect(pc,r[1]); r[0]=trial%11 ? 0 : UINT32_MAX; break;
        case 0x9c980:
            CHECK(!strcmp(name,(char*)ram+r[0]));
            effect(pc,r[2]); r[0]=trial%13==0 ? 5 : 0; break;
        case 0x9d0e0:
            CHECK(!strcmp(name,(char*)ram+r[1]) && r[2]==INPUT && r[3]==size);
            CHECK(!memcmp(ram+INPUT,data,size));
            effect(pc,r[3]); r[0]=trial%7==0 ? 3 : 0; break;
        case 0x967f0: CHECK(r[2]==295); return NV_ASSERT;
        default: CHECK(0);
        }
        cpu.pc=r[14];
    }
    CHECK(r[13]==STACK);
    return (int)r[0];
}

#endif
int main(void)
{
#ifdef ARM_ORACLE
    unsigned skipped=0;
#else
    load_constants(&cpu);
#endif
    NvStore s={.lock=lock,.lookup=lookup,.read=read_value,.reserve=reserve,
        .retire=retire,.append=append,.compact=compact,.scratch=scratch,.capacity=sizeof scratch};
    unsigned valid[100],n=0;
    for(key=0;key<65536;key++) {
        int present=nv_name(key,name);
        CHECK(present==execute(0x83ea8,key,NAME,0));
        if(present) { CHECK(n<100 && !strcmp(name,(char*)ram+NAME)); valid[n++]=key; }
    }
    CHECK(n==67);
    for(trial=0;trial<8192;trial++) {
        key=valid[trial%n];
        CHECK(nv_name(key,name));
        strcpy((char*)ram+NAME,name);
        size=trial%31==0 ? 1072 : trial%65;
        for(U j=0;j<size;j++) previous[j]=data[j]=(uint8_t)(trial+j);
        if(size && trial%3) data[size-1]^=1;
        memcpy(ram+INPUT,data,size);
        s.ready=ram[0x4209fe]=trial%17!=0;
        s.collect=ram[0x4209fc]=(trial>>2)&1;
        count=seen=0;
        memset(scratch,0xcc,sizeof scratch);
        memset(ram+HEAP,0xcc,sizeof scratch);
        int status=nv_write(&s,key,data,size);
#ifdef ARM_ORACLE
        /* The stock assertion handler does not return. */
        if(status==NV_ASSERT) skipped++;
        else
#endif
        {
            CHECK(status==execute(0x841cc,key,size,INPUT));
            CHECK(count==seen && !memcmp(scratch,ram+HEAP,sizeof scratch));
        }
        count=seen=0;
        memset(scratch,0xcc,sizeof scratch);
        memset(ram+HEAP,0xcc,sizeof scratch);
        status=nv_read(&s,key,scratch,size);
        CHECK(status==execute(0x84158,key,size,HEAP));
        CHECK(count==seen && !memcmp(scratch,ram+HEAP,sizeof scratch));
        count=seen=0;
        status=nv_update(&s,name,NULL,0);
        CHECK(status==execute(0x9d83c,NAME,0,0));
        CHECK(count==seen);
    }
#ifdef ARM_ORACLE
    print("65536 NV keys agree with stock ARM, operations and skipped assertions (hex) ");
    hex(24576-skipped); hex(skipped); print("\ndone\n");
#else
    puts("65536 NV keys, 67 names and 24576 read/write/delete cases match translated ARM");
#endif
    return 0;
}

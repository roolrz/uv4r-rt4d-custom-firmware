#include "machine.h"
#include "kv_image.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { PAGE=4096, SIZE=4*PAGE, STACK=0x600000, END=0x8000, KEY=0x500000, VALUE=0x501000 };
#ifdef ARM_ORACLE
#include "at_arm.h"
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
#else
static uint8_t ram[0x700000];
#define CHECK(x) do { if(!(x)){fprintf(stderr,"op %u trial %u pc %x line %d %s\n",kind,trial,cpu.pc,__LINE__,#x);exit(1);} } while(0)
#endif
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static unsigned kind,trial,erases;
static uint8_t disk[SIZE+32],copy[SIZE],scratch[4080];
static KvImage m;

U arm_service_9dc68(U a,U p,U n)
{
    CHECK(n<=SIZE && a<=sizeof disk-n);
    memcpy(ram+p,disk+a,n);
    return 0;
}
U arm_service_9dcf8(U a,U p,U n)
{
    CHECK(n<=SIZE && a<=SIZE-n);
    for(U i=0;i<n;i++) disk[a+i]&=ram[p+i];
    return 0;
}
U arm_service_9dc88(U a,U n)
{
    CHECK(n==PAGE && !(a%PAGE) && a<=SIZE-PAGE);
    memset(disk+a,255,PAGE);
    erases++;
    return 0;
}
void arm_service_9dd34(void) {}
void arm_service_9dd18(void) {}
void arm_service_9dd28(void) {}

static U run(U entry,U a,U b,U c)
{
    cpu.pc=entry;
#ifdef ARM_ORACLE
    return ((U (*)(U,U,U))entry)(a,b,c);
#else
    U *r=cpu.r;
    r[0]=a; r[1]=b; r[2]=c; r[13]=STACK; r[14]=END;
    for(U i=0;cpu.pc!=END;i++) {
        CHECK(!cpu.stop && i<3000000);
        switch(cpu.pc) {
        case 0x9dcf8: r[0]=arm_service_9dcf8(r[0],r[1],r[2]); break;
        case 0x9dc68: r[0]=arm_service_9dc68(r[0],r[1],r[2]); break;
        case 0x9dc88: r[0]=arm_service_9dc88(r[0],r[1]); break;
        case 0x9dd34: case 0x9dd18: case 0x9dd28: break;
        case 0xafe2c: r[0]=strlen((char *)ram+r[0]); break;
        case 0xae76c: memset(ram+r[0],r[1],r[2]); break;
        case 0xafe8c: r[0]=memcmp(ram+r[0],ram+r[1],r[2]); break;
        case 0xaff9c: memcpy(ram+r[0],ram+r[1],r[2]); break;
        default: execute_one(&cpu); continue;
        }
        cpu.pc=r[14];
    }
    CHECK(r[13]==STACK);
    return r[0];
#endif
}
static void setup(void)
{
    erases=0;
    memset(disk,255,sizeof disk);
    for(U i=0;i<SIZE;i+=PAGE) {
        disk[i]=disk[i+1]=127;
        memcpy(disk+i+4,"EF40",4);
    }
    memset(ram+0x420940,0,0x100);
    memset(ram+0x420978,255,128);
    memset(ram+0x420a18,255,32);
    write_mem(&cpu,0x400414,SIZE,4);
    ram[0x4209fe]=1;
    CHECK(kv_image_open(&m,copy,SIZE,scratch,sizeof scratch)==NV_OK);
}
static void compare(void)
{
#ifndef ARM_ORACLE
    for(unsigned i=0;i<SIZE;i++) if(copy[i]!=disk[i]) {
        fprintf(stderr,"offset %x C %x ARM %x\n",i,copy[i],disk[i]); break;
    }
#endif
    CHECK(!memcmp(copy,disk,SIZE));
    CHECK(m.store.collect==ram[0x4209fc]);
    CHECK(m.sector.replacing==ram[0x4209ff]);
    CHECK(!memcmp(m.bounds,ram+0x420a18,sizeof m.bounds));
    CHECK(!memcmp(m.keys,ram+0x420978,sizeof m.keys));
}
static void update(unsigned index,unsigned n,int remove)
{
    char *key=(char *)ram+KEY;
    strcpy(key,"CHANNELG_0");
    key[9]+=index;
    for(unsigned i=0;i<n;i++) ram[VALUE+i]=trial+i;
    U actual=nv_update(&m.store,key,remove ? NULL : ram+VALUE,n);
    U stock=run(0x9d83c,KEY,remove ? 0 : VALUE,n);
    CHECK(stock==actual);
    compare();
}
int main(void)
{
#ifndef ARM_ORACLE
    load_constants(&cpu);
#endif
    kind=0;
    for(trial=0;trial<1024;trial++) {
        setup();
        for(unsigned i=0;i<4;i++) {
            unsigned state=(trial>>(2*i))&3;
            unsigned base=i*PAGE;
            disk[base]=(uint8_t)(255u>>state);
            if(!state) disk[base+4]=0;
            if(state==2) {
                unsigned end=base+PAGE-64-32*i;
                write_mem(&cpu,0x420a18+8*i,base,4);
                write_mem(&cpu,0x420a1c+8*i,end,4);
                m.bounds[i].base=base;
                m.bounds[i].end=end;
            }
        }
        memcpy(copy,disk,SIZE);
        U n=trial<256 ? 63 : trial<512 ? 64 : trial<768 ? 160 : 4080;
        U a=kv_image_reserve(&m,n);
        U b=run(0x9d088,0x420a00,n,0);
        CHECK(a==b);
        if(a!=UINT32_MAX) {
            CHECK(m.sector.base==read_mem(&cpu,0x420a04,4));
            CHECK(m.sector.free_bytes==read_mem(&cpu,0x420a10,4));
        }
        compare();
    }
    kind=1;
    for(trial=0;trial<128;trial++) {
        setup();
        memcpy(copy,disk,SIZE);
        update(0,1+trial,0);
        update(1,trial+33,0);
        update(0,trial+4,0);
        update(1,0,1);
        update(1,0,1);
        /* Make sector 0 a source and leave exactly one spare. */
        disk[0]=copy[0]=31;
        disk[PAGE]=copy[PAGE]=31;
        disk[2*PAGE]=copy[2*PAGE]=31;
        if(trial%4==0) disk[3*PAGE]=copy[3*PAGE]=31;
        ram[0x4209fc]=m.store.collect=1;
        ram[0x4209fd]=m.recovering=trial%2;
        kv_image_collect(&m);
        run(0x9d00c,0,0,0);
        compare();
        CHECK(erases==1 && disk[0]==127);
        CHECK(m.failed_moves==(trial%4==0));
        if(!m.failed_moves) {
            uint8_t value[132]={0};
            CHECK(nv_read(&m.store,546,value,sizeof value)==NV_OK);
            CHECK(!memcmp(value,ram+VALUE,trial+4));
        }
    }
    kind=2;
    for(trial=0;trial<256;trial++) {
        setup();
        memcpy(copy,disk,SIZE);
        unsigned scenario=trial%8;
        if(scenario==0) memset(disk,255,SIZE);
        else if(scenario==1) disk[2*PAGE+4]=0;
        else {
            update(0,trial+3,0);
            if(scenario==2) disk[16]=0x7f;
            if(scenario==3) disk[16]=0x1f;
            if(scenario==4) {
                update(0,trial+6,0);
                disk[16]=0x1f;
            }
            if(scenario==5) disk[16+12]^=0x80;
            if(scenario==6) {
                disk[1]=31;
                disk[PAGE]=disk[2*PAGE]=31;
            }
            if(scenario==7) disk[1]=63;
        }
        memcpy(copy,disk,SIZE);
        CHECK(kv_image_open(&m,copy,SIZE,scratch,sizeof scratch)==NV_OK);
        memset(ram+0x420940,0,0x100);
        memset(ram+0x420978,255,128);
        memset(ram+0x420a18,255,32);
        write_mem(&cpu,0x400410,0,4);
        const KvDefault defaults[]={
            {"GLOBAL",(const uint8_t *)"defaults",0},
            {"CHANNELG_0",(const uint8_t *)"abc\0def",7}
        };
        for(unsigned i=0;i<2;i++) {
            U ptr=KEY+128*i;
            strcpy((char *)ram+ptr,defaults[i].key);
            memcpy(ram+ptr+32,defaults[i].value,defaults[i].length ? defaults[i].length : 9);
            write_mem(&cpu,VALUE+i*12,ptr,4);
            write_mem(&cpu,VALUE+i*12+4,ptr+32,4);
            write_mem(&cpu,VALUE+i*12+8,defaults[i].length,4);
        }
        CHECK(kv_image_recover(&m,defaults,2)==NV_OK);
        CHECK(run(0x9db20,VALUE,2,0)==NV_OK);
        CHECK(!ram[0x4209fd] && ram[0x4209fe]==1);
        compare();
        if(!scenario) {
            uint8_t bytes[8];
            CHECK(erases==8 && nv_read(&m.store,502,bytes,8)==NV_OK);
            CHECK(!memcmp(bytes,"defaults",8));
            CHECK(nv_read(&m.store,546,bytes,7)==NV_OK && !memcmp(bytes,"abc\0def",7));
        }
    }
    kind=3;
    setup();
    memcpy(copy,disk,SIZE);
    for(trial=0;trial<256;trial++) {
        update(trial%3,trial%5==0 ? 1072 : 180+trial%127,0);
    }
    CHECK(erases>8 && !m.failed_moves);
#ifdef ARM_ORACLE
    print("1024 allocations, 256 recoveries and 128 GC sequences and 256 consecutive updates match stock ARM\ndone\n");
#else
    puts("1024 allocations, 256 recoveries and 128 GC sequences and 256 consecutive updates match translated ARM");
#endif
    return 0;
}

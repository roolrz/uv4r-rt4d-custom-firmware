#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { BASE=0x42591e, OUT=0x4257ec, STACK=0x600000, END=0x8000 };
#ifdef ARM_ORACLE
#include "at_arm.h"
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
#else
static uint8_t ram[0x700000];
#endif
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static U run(U index,U mode)
{
#ifdef ARM_ORACLE
    return ((U (*)(U,U))0x73620)(index,mode);
#else
    U *r=cpu.r;
    r[0]=index; r[1]=mode; r[13]=STACK; r[14]=END; cpu.pc=0x73620;
    for(U i=0;cpu.pc!=END;i++) {
        U pc=cpu.pc;
        if(cpu.stop || i>300000) {printf("stop %x %x\n",pc,cpu.stop); exit(1);}
        if(pc>=0x72c90 && pc<0x768b8) { execute_one(&cpu); continue; }
        if(pc==0xae76c) memset(ram+r[0],r[1],r[2]);
        else if(pc==0x27dbc) r[0]/=r[1];
        else if(pc==0x27ed0) r[0]=(int)r[0]/(int)r[1];
        else {printf("unknown %x\n",pc); exit(1);}
        cpu.pc=r[14];
    }
    return r[0];
#endif
}
#include "channel_profile.h"
static unsigned seed=735;
static U next(U max) {seed=1664525*seed+1013904223u;return (seed>>8)%max;}
int main(void)
{
#ifndef ARM_ORACLE
    load_constants(&cpu);
#endif
    Codeplug book={ram+BASE,CONFIG_SIZE,0,0};
    ChannelProfile profile={.upper={ram+0x42dcfe,1205},.lower={ram+0x42e1b3,1205}};
    for(unsigned t=0;t<16384;t++){
        U base=t&1 ? 400000000 : 100000000;
        U b=t&1 ? 0x42dcfe : 0x42e1b3;
        U n=2+next(11), index=next(3), reverse=next(2);
        U p=BASE+10852;
        ram[p+2]=1+next(2);
        write_mem(&cpu,p+20,base,4);
        p+=67*index;
        ram[p+2]=1+next(2);
        ram[p+24]=next(2)?3:0;
        write_mem(&cpu,p+16,base+next(250000)-30000,4);
        write_mem(&cpu,p+20,base+next(250000)-30000,4);
        write_mem(&cpu,b+10,next(65536),2);
        write_mem(&cpu,b+12,next(65536),2);
        ram[b+1112]=n;
        write_mem(&cpu,b+18,n,2);
        for(U i=0;i<n;i++) {
            write_mem(&cpu,b+1114+4*i,base+i*20433,4);
            write_mem(&cpu,b+20+84*i,base+i*21888,4);
            write_mem(&cpu,b+24+84*i,base+i*17888,4);
            for(U j=28;j<104;j+=2)write_mem(&cpu,b+84*i+j,next(t<8192?1024:65536),2);
        }
        if (t%64==1) ram[p+2]=0;
        if (t%64==2) write_mem(&cpu,b+18,1,2);
        if (t%64==3) write_mem(&cpu,b+1118,base+500,4);
        int expected=run(index,reverse);
        int actual=apply_profile(&profile,&book,0,index,reverse);
        if(expected!=actual || memcmp(ram+OUT,profile.bytes,76)){
#ifdef ARM_ORACLE
            print("FAIL "); hex(t); hex(expected); hex(actual); print("\n");
            for (;;) {}
#else
            printf("trial %u n %u index %u mode %u/%u special %u rx %d tx %d reverse %u ret %d/%d\n",
               t,n,index,ram[BASE+10854],ram[p+2],ram[p+24],(int)(read_mem(&cpu,p+20,4)-base),
               (int)(read_mem(&cpu,p+16,4)-base),reverse,expected,actual);
            for(U j=0;j<76;j++)if(ram[OUT+j]!=profile.bytes[j])
                printf("offset %u ARM %u model %u\n",j,ram[OUT+j],profile.bytes[j]);
            return 1;
#endif
        }
    }
#ifdef ARM_ORACLE
    print("16384 channel profiles match stock ARM\ndone\n");
#else
    puts("16384 channel profiles match translated ARM");
#endif
    return 0;
}

#include "requests.h"
#include "commands.h"
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "flows.h"

enum { INPUT=0x500000, HEAP=0x510000, STACK=0x600000, END=0x8000 };
static uint8_t ram[0x700000];
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static unsigned cmd,t,n,tests;
static Request request;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"request %x t=%u size=%u pc=%x line %d: %s\n",cmd,t,n,cpu.pc,__LINE__,#x); exit(1); } } while (0)

static void invoke(uintptr_t fn,uintptr_t a,uintptr_t b)
{
    cpu.pc=fn;
    cpu.r[0]=a==(uintptr_t)(ram+INPUT) ? INPUT : a;
    cpu.r[1]=b;
}

static int test(void)
{
    static const unsigned sizes[]={1,2,3,4,5,7,8,9,10,16,34,127,256,257,258,511,6,17,18,20,21,22,23,24,30,31,32,33,11,12,13,14};
    n=sizes[t%32];
    uint8_t *packet=ram+INPUT;
    packet[0]=0x68;
    packet[1]=cmd;
    packet[6]=n>>8;
    packet[7]=n;
    for (unsigned i=0;i<n;i++) packet[i+8]=(t/32+i*(7+t%5))&255;
    if (t>=8192) {
        memset(packet+8,(t-8192)/32,n);
        if (t>=8320) packet[8]=5;
    }
    if (t>=8352) {
        n=cmd==0x19 ? 7 : cmd==0x2e ? 19+t%2 : 32;
        memset(packet+8,1,n);
        packet[6]=0;
        packet[7]=n;
        if (cmd==0x39 || cmd==0x38) packet[8]=t%5+1;
        if (cmd==7) packet[8]=9;
        if (cmd==0x2e || cmd==0x30) {
            for (unsigned i=6;i<14;i++) packet[i+8]=i+t;
        }
    }
    packet[n+8]=0x10;
    uint8_t alt=ram[0x411bf0]=2;
    ram[0x42202e]=(cmd==0x2b);
    uint8_t copy[513];
    memcpy(copy,packet+8,n+1);
    enum Decision d=build_request(&request,cmd,copy,n,&alt);
    if (d==UNRESOLVED || d==INCOMPLETE) return 0;
    CommandFlags flags={0};
    cpu.pc=0;
    dispatch_standard(packet,&flags,invoke);
    CHECK(cpu.pc);
    cpu.r[13]=STACK;
    cpu.r[14]=END;
    write_mem(&cpu,0x42eb04,0x332211,4);
    memset(ram+HEAP,0xcc,2048);
    unsigned allocated=0;
    for (unsigned i=0;;i++) {
        CHECK(i<15000 && !cpu.stop);
        U *r=cpu.r;
        if (cpu.pc==END) {
            CHECK(d==NO_ACTION);
            break;
        } else if (cpu.pc==0xa0a6c) {
            CHECK(r[0]==HEAP);
            memset(ram+HEAP,0xcc,2048);
        } else if (cpu.pc==0xa09fc) {
            allocated=r[0];
            CHECK(allocated<=2048);
            r[0]=HEAP;
        } else if (cpu.pc==0xae76c || cpu.pc==0xae510) {
            CHECK((r[0]>=HEAP && r[0]+r[2]<=HEAP+allocated) || (cmd==0x19 && r[0]==STACK-56 && r[2]==30));
            if (cpu.pc==0xae76c) memset(ram+r[0],r[1],r[2]);
            else {
                CHECK(r[1]>=INPUT && r[1]+r[2]<=INPUT+8+n);
                memcpy(ram+r[0],ram+r[1],r[2]);
            }
        } else if (cpu.pc==0x7eb60) {
            CHECK(d==POST_MESSAGE && r[0]==request.message && r[3]==0x332211);
            CHECK(request.size==r[2] && r[1]==HEAP && r[2]==allocated);
            for (unsigned k=0;k<r[2];k++) if (request.bytes[k]!=ram[HEAP+k]) {
                fprintf(stderr,"offset %u C %02x ARM %02x\n",k,request.bytes[k],ram[HEAP+k]);
                CHECK(0);
            }
            observe(0,cmd,1,request.bytes[4],request.message);
            if (cmd==0x57) CHECK(ram[HEAP+14]==255 && ram[HEAP+15]==255);
            break;
        } else if (cpu.pc==0x29510) {
            CHECK((d==ACCEPT || d==REJECT) && r[0]==request.command && (r[1]==1)==(d==ACCEPT));
            break;
        } else {
            CHECK(cpu.pc>=0x29510 && cpu.pc<0x33750);
            execute_one(&cpu);
            continue;
        }
        cpu.pc=r[14];
    }
    if(cmd==0x86) CHECK(!memcmp(copy,packet+8,n));
    CHECK(alt==ram[0x411bf0]);
    tests++;
    return 1;
}

int main(int argc,char **argv)
{
    load_constants(&cpu);
    memcpy(ram+0x400020,ram+0x15bbf8,72656);
    unsigned routes=0;
    for (cmd=0;cmd<256;cmd++) {
        unsigned start=tests;
        for (t=0;t<8384;t++) test();
        if (start!=tests) routes++;
    }
    CHECK(!save_flows(argc>1 ? argv[1] : NULL));
    printf("%u request handlers, %u mailbox and status checks OK\n",routes,tests);
}

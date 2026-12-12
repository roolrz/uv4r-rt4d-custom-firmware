/* Export only the tone scores and the addresses/lengths of local speech
 * assets. The resulting private table is checked independently in QEMU. */
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LENGTH=0x500000, LIST=0x500010, END=0x8000 };
static uint8_t ram[0x700000];
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};

static unsigned lookup(unsigned id,unsigned mode,unsigned language)
{
    memset(ram+LENGTH,0,528);
    ram[0x42591e + 110]=language;
    cpu.pc=0x842d0;
    cpu.r[0]=id; cpu.r[1]=mode; cpu.r[2]=LENGTH; cpu.r[3]=LIST;
    cpu.r[13]=0x600000; cpu.r[14]=END;
    for(unsigned i=0;cpu.pc!=END;i++) {
        if(cpu.stop || cpu.pc<0x842d0 || cpu.pc>0x84b74 || i>2000) exit(1);
        execute_one(&cpu);
    }
    return cpu.r[0] ? read_mem(&cpu,LENGTH,2) : 0;
}
int main(void)
{
    load_constants(&cpu);
    puts("static const struct { unsigned n; PromptPart part[64]; } tones[48]={");
    for(unsigned i=1;i<=47;i++) {
        unsigned n=lookup(i,1,0);
        if(n>64) return 1;
        if(!n) continue;
        printf("[%u]={%u,{",i,n);
        for(unsigned j=0;j<n;j++)
            printf("{%u,%u},",(unsigned)read_mem(&cpu,LIST+8*j,4),(unsigned)read_mem(&cpu,LIST+8*j+4,4));
        puts("}},");
    }
    puts("};\nstatic const PromptPart speech[2][75]={");
    for(unsigned lang=0;lang<=1;lang++) {
        puts("{");
        for(unsigned i=0;i<=74;i++) {
            unsigned n=lookup(i,2,lang);
            if(n) printf("[%u]={0x%x,%u},\n",i,(unsigned)read_mem(&cpu,LIST,4),n);
        }
        puts("},");
    }
    puts("};");
}

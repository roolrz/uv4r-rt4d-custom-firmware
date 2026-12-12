/* Run the translated UART dispatcher, intercepting the same device calls
 * as tests/application.py. No command is sent to a physical device. */
#include "machine.h"
#include "commands.h"
#include <stdio.h>
#include <stdlib.h>

enum { PACKET_ADDR=0x500000, STACK=0x600000, RETURN=0x8000 };
static uint8_t memory[0xa00000];
static Cpu cpu={.memory=memory,.size=sizeof memory,.cpsr=0xd3};
static U expected[2][3], count, seen, cmd;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "cmd %x site %x pc %x stop %u line %d: %s\n", \
    cmd,cpu.site,cpu.pc,cpu.stop,__LINE__,#x); exit(1); } } while (0)

static void expect(uintptr_t target,uintptr_t a,uintptr_t b)
{
    if (a==(uintptr_t)(memory+PACKET_ADDR)) a=PACKET_ADDR;
    CHECK(count<2);
    expected[count][0]=target;
    expected[count][1]=a;
    expected[count++][2]=b;
}

static void observe(void)
{
    CHECK(seen<count && expected[seen][0]==cpu.pc);
    if (cpu.pc!=0x33844 && cpu.pc!=0x2e058 && cpu.pc!=0x2fd70)
        CHECK(expected[seen][1]==cpu.r[0]);
    if (cpu.pc==0x29510 || cpu.pc==0x3071c)
        CHECK(expected[seen][2]==cpu.r[1]);
    seen++;
}

int main(void)
{
    load_constants(&cpu);
    uint8_t *packet=memory+PACKET_ADDR;
    memory[0x411bfc]=1;
    for (cmd=0;cmd<2048;cmd++) {
        CommandFlags flags={(cmd>>8)&1,(cmd>>9)&1,cmd>>10};
        memory[0x411bf1]=flags.started;
        memory[0x42202e]=flags.option;
        memory[0x411bf6]=flags.busy;
        write_mem(&cpu,0x4179a0,1,2);
        unsigned size=cmd%1025;
        packet[0]=0x68;
        packet[1]=cmd;
        packet[6]=size>>8;
        packet[7]=size;
        packet[8+size]=0x10;
        count=seen=0;
        dispatch_standard(packet,&flags,expect);
        cpu.pc=0x3f648;
        cpu.r[0]=PACKET_ADDR;
        cpu.r[13]=STACK;
        cpu.r[14]=RETURN;
        unsigned released=0;
        for (unsigned steps=0;cpu.pc!=RETURN;steps++) {
            CHECK(!cpu.stop && steps<50000);
            if (cpu.pc==0x40678) cpu.r[0]=0;
            else if (cpu.pc==0xa0a6c) {
                CHECK(cpu.r[0]==PACKET_ADDR);
                released++;
            } else if (cpu.site>=0x33ea4 && cpu.site<0x3446c &&
                       cpu.r[14]==cpu.site+4 && cpu.pc!=cpu.r[14]) observe();
            else {
                execute_one(&cpu);
                continue;
            }
            cpu.pc=cpu.r[14];
        }
        CHECK(!cpu.stop && seen==count && released==1 && cpu.r[13]==STACK);
        CHECK(memory[0x411bf1]==flags.started && memory[0x42202e]==flags.option);
        CHECK(!read_mem(&cpu,0x4179a0,2));
    }
    puts("2048 translated host UART routes agree with the C dispatch table");
    return 0;
}

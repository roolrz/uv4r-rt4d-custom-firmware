/* Exercise original translated service startup with unavailable external
 * records. Intercept storage, message allocation and UART output only. */
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t memory[0xa00000];
static Cpu cpu;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"init line %d pc=%x site=%x stop=%u: %s\n", \
    __LINE__,cpu.pc,cpu.site,cpu.stop,#x); exit(1); } } while (0)

static void probe(unsigned nonempty)
{
    memset(memory,0,sizeof memory);
    cpu=(Cpu){.memory=memory,.size=sizeof memory,.cpsr=0xd3};
    load_constants(&cpu);
    memcpy(memory+0x400020,memory+0x15bbf8,0x11bd0);
    unsigned reads=0,checks=0,lookups=0,outputs=0;
    for (unsigned pass=0;pass<2;pass++) {
        cpu.pc=0x7f008;
        cpu.r[13]=0x600000;
        write_mem(&cpu,0x600004,0x8000,4);
        for (unsigned step=0;cpu.pc!=0x8000;step++) {
            CHECK(step<500000 && !cpu.stop);
            U a=cpu.r[0], b=cpu.r[1], c=cpu.r[2];
            switch (cpu.pc) {
            case 0x8e54c:
                CHECK(!pass && a<sizeof memory-256);
                if (reads<2) CHECK(b==8 && c==(reads ? 0x10048u : 0x10024u));
                else CHECK(b==256 && c==0x10f00-(reads-2)*256 && c>=0x10100);
                memset(memory+a,255,b);
                if (nonempty && c==nonempty) memory[a+255]=0;
                reads++;
                cpu.r[0]=0;
                break;
            case 0x9d794:
                CHECK(!pass && a==0xd2417 && !strcmp((char *)memory+a,"os_key") && c==96);
                write_mem(&cpu,cpu.r[3],0,4);
                lookups++;
                cpu.r[0]=0;
                break;
            case 0xa09fc:
                CHECK(!pass && a==12);
                cpu.r[0]=0x500000;
                break;
            case 0x4d260:
                CHECK(!pass && a==0x500000 && b==12);
                outputs++;
                cpu.r[0]=0;
                break;
            case 0x27a40:
                CHECK(!pass);
                checks++;
                execute_one(&cpu);
                continue;
            default:
                CHECK(cpu.pc!=0x7f014 && cpu.pc!=0x276e8 && cpu.pc!=0x9d83c);
                execute_one(&cpu);
                continue;
            }
            cpu.pc=cpu.r[14];
        }
        CHECK(!cpu.stop && !cpu.r[0] && cpu.r[13]==0x600008);
        CHECK(memory[0x411c30]==1 && read_mem(&cpu,0x417958,2)==1);
        CHECK(lookups==1 && outputs==1 && checks==(nonempty ? 3u : 2u));
        CHECK(reads==(nonempty ? 3+(0x10f00-nonempty)/256 : 17));
    }
    printf("page=%x reads=%u checks=%u failure cached, later services skipped\n",nonempty,reads,checks);
}
int main(void)
{
    probe(0);
    probe(0x10f00);
    probe(0x10800);
    probe(0x10100);
    return 0;
}

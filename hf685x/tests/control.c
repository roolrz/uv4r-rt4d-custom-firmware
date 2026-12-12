/* Cross-check translated transfers against independent objdump targets,
 * original table entries and ARM conditions. No guest code runs natively. */
#include "machine.h"
#include <stdio.h>
#include <string.h>

static uint8_t mem[0x200000];
typedef struct { U pc,kind,arg,value,cond; } Case;
enum { B, BL, BX, BLX, VECTOR, TABLE, INLINE, PCMOV, PCADD, CPSR, SPSR,
       SETC, SETS, IRQRET, RESTORE, PLATFORM_OP, UNDEF };

static int active(U code,U f)
{
    int n=(f>>3)&1,z=(f>>2)&1,c=(f>>1)&1,v=f&1;
    const int matches[]={z,!z,c,!c,n,!n,v,!v,c&&!z,!c||z,n==v,n!=v,
                         !z&&n==v,z||n!=v,1,0};
    return matches[code];
}

int main(void)
{
    Cpu initial={.memory=mem,.size=sizeof mem};
    load_constants(&initial);
    Case test;
    unsigned count=0;
    while (fread(&test,sizeof test,1,stdin)==1) {
        for (U i=0;i<16;i++) {
            Cpu s={.memory=mem,.size=sizeof mem,.cpsr=(i<<28)|0xd3,
                   .spsr=0x600000d3,.pc=test.pc};
            for (U k=0;k<15;k++) s.r[k]=0x4010+4*k;
            U a=test.arg,v=test.value;
            if (test.kind==TABLE || test.kind==INLINE) s.r[a]=v>>24;
            if (test.kind==SETC && a<15) s.r[a]=0x93;
            if (test.kind==RESTORE) {
                s.r[13]=0x180000;
                for (U k=0;k<15;k++) write_mem(&s,s.r[13]+4*k,0x5100+4*k,4);
            }
            U regs[15],pc=test.pc+4,flags=s.cpsr,saved=s.spsr,stop=0;
            memcpy(regs,s.r,sizeof regs);
            if (active(test.cond,i)) switch (test.kind) {
            case BL: regs[14]=pc; /* fall through */
            case B: case VECTOR: pc=v; break;
            case BX: case BLX:
                pc=s.r[a];
                if (test.kind==BLX) regs[14]=test.pc+4;
                break;
            case TABLE: case INLINE: pc=v&0xffffff; break;
            case PCMOV: regs[14]=test.pc+8; break;
            case PCADD: regs[a]=test.pc+8+(v==UINT32_MAX ? regs[a] : v); break;
            case CPSR: regs[a]=flags; break;
            case SPSR: regs[a]=saved; break;
            case SETC: flags=(flags&~255u)|(a==15 ? v : regs[a]); break;
            case SETS: saved=regs[a]; break;
            case IRQRET: flags=saved; pc=regs[14]-4; break;
            case RESTORE:
                for (U k=0;k<13;k++) regs[k]=0x5100+4*k;
                regs[13]+=60; regs[14]=0x5134; pc=0x5138; flags=saved;
                break;
            case PLATFORM_OP: stop=a ? WAIT_INTERRUPT : PLATFORM; break;
            case UNDEF: stop=UNDEFINED; break;
            default: return 2;
            }
            execute_one(&s);
            if (s.pc!=pc || s.cpsr!=flags || s.spsr!=saved || s.stop!=stop ||
                s.site!=test.pc || memcmp(s.r,regs,sizeof regs)) {
                fprintf(stderr,"control %x kind %u flags %x target %x/%x status %x/%x stop %u/%u\n",
                        test.pc,test.kind,i,s.pc,pc,s.cpsr,flags,s.stop,stop);
                return 1;
            }
            count++;
        }
    }
    printf("%u control and status checks OK\n",count);
    return ferror(stdin) || !count;
}

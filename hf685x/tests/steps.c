/* Compare one isolated ARM operation with its translated C at the original
 * PC. The emulator loads a table of three-instruction probes at 0x500000.
 * Memory probes address synthetic RAM or read-only application literals. */
#include <stdint.h>
typedef uint32_t Word;
typedef struct { Word load,op,back,pc,original,capture; } Probe;
typedef struct { Word r[15], flags; } State;
typedef struct { State state; Word memory; } Result;
enum { CASES=16, SCRATCH=0x300000, WORDS=32 };
static int memory_op(Word w)
{
    unsigned group=(w>>25)&7;
    return group==2 || group==3 || group==4 ||
        (group==0 && (w&0x90)==0x90 && (w&0x60));
}
static void prepare(State *in,const Probe *p,volatile Word *scratch)
{
    Word w=p->original, rn=(w>>16)&15, group=(w>>25)&7;
    if (rn==15) {
        /* The probe runs away from its original address. Use a spare
         * register for the original PC+8 in literal loads only. */
        in->r[(p->op>>16)&15]=p->pc+8;
        return;
    }
    Word base=SCRATCH+64;
    for (unsigned i=0;i<WORDS;i++) scratch[i]=p->pc^(i*0xb59d63f1u)^in->flags;
    if (group==4) {
        if (w&0x8000) {
            /* POP with a PC destination must return to the harness. */
            for (unsigned i=0;i<WORDS;i++) scratch[i]=p->capture;
        }
    } else {
        if (((w>>12)&15)==15) scratch[16]=p->capture;
        Word offset=0;
        if (group==2) offset=w&4095;
        else if (group==0 && (w&(1<<22))) offset=((w>>4)&240)|(w&15);
        else {
            in->r[w&15]=8;
            if (group==0) offset=8;
            else if (((w>>5)&3)==0) offset=8u<<((w>>7)&31);
            else offset=8u>>((w>>7)&31);
        }
        if (w&(1<<24)) base+=(w&(1<<23)) ? 0u-offset : offset;
    }
    in->r[rn]=base;
}

static Word fingerprint(volatile Word *mem)
{
    Word h=2166136261u;
    for (unsigned i=0;i<WORDS;i++) h=(h^mem[i])*16777619u;
    return h;
}

static void inputs(State *in,Word pc,Word trial)
{
    static const Word edges[16]={0,1,31,32,33,63,64,255,0x7fffffff,0x80000000,
        0xffffffff,0xffff,0x7fff8000,0x80007fff,0x80008000,0x7fff7fff};
    Word seed=pc^trial;
    for (unsigned j=0;j<15;j++) {
        seed=seed*1664525u+1013904223u;
        in->r[j]=trial&2 ? seed : edges[(j+trial+(pc>>2))&15];
    }
    in->flags=trial<<28;
}
#ifdef HOST
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    static Word backing[(SCRATCH+4096)/4];
    uint8_t *mem=(uint8_t *)backing;
    Cpu initial={.memory=mem,.size=sizeof backing};
    load_constants(&initial);
    Word *scratch=backing+SCRATCH/4;
    Probe p;
    while (fread(&p,sizeof p,1,stdin)==1) {
        if (fwrite(&p,sizeof p,1,stdout)!=1) return 1;
        for (unsigned i=0;i<CASES;i++) {
            State state;
            inputs(&state,p.pc,i);
            int ram=memory_op(p.original);
            if (ram) prepare(&state,&p,scratch);
            Cpu s={.pc=p.pc,.cpsr=state.flags|0xd3,.memory=mem,.size=sizeof backing};
            for (unsigned j=0;j<15;j++) s.r[j]=state.r[j];
            execute_one(&s);
            if (s.stop || (s.pc!=p.pc+4 && s.pc!=p.capture)) {
                fprintf(stderr,"unexpected transfer at %x\n",p.pc);
                return 1;
            }
            for (unsigned j=0;j<15;j++) state.r[j]=s.r[j];
            state.flags=s.cpsr&0xf8000000u;
            Result result={state,ram ? fingerprint(scratch) : 0};
            if (fwrite(&result,sizeof result,1,stdout)!=1) return 1;
        }
    }
    return ferror(stdin) || fflush(stdout);
}
#else
typedef struct { Probe p; Result expected[CASES]; } Group;
_Static_assert(sizeof(Group)==1112,"probe group layout");
State output;
extern void execute(const State *s,Word flags,const Probe *site);
__asm__(".global _start\n_start:\n ldr sp,=0x400000\n b test\n"
        "execute:\n push {r4-r11,lr}\n str sp,saved_sp\n msr CPSR_f,r1\n bx r2\n"
        ".global capture\ncapture:\n str r0,saved_r0\n ldr r0,=output+4\n"
        "stmia r0!,{r1-r14}\n mrs r1,cpsr\n and r1,r1,#0xf8000000\n str r1,[r0]\n"
        "ldr r1,saved_r0\n str r1,[r0,#-60]\n ldr sp,saved_sp\n pop {r4-r11,pc}\n"
        "saved_sp: .word 0\nsaved_r0: .word 0\n.ltorg\n");

static void emit(char c) { *(volatile Word *)0x101f1000=c; }
static void print(const char *s) { while (*s) emit(*s++); }
static void hex(Word v)
{
    for (int i=28;i>=0;i-=4) emit("0123456789abcdef"[(v>>i)&15]);
    emit(' ');
}

void test(void)
{
    const Group *groups=(const Group *)0x500000;
    unsigned k=0;
    for (;groups[k].p.pc;k++) {
        const Group *g=groups+k;
        for (unsigned i=0;i<CASES;i++) {
            State in;
            inputs(&in,g->p.pc,i);
            volatile Word *scratch=(volatile Word *)SCRATCH;
            int ram=memory_op(g->p.original);
            if (ram) prepare(&in,&g->p,scratch);
            execute(&in,in.flags,&g->p);
            if (ram && fingerprint(scratch)!=g->expected[i].memory) {
                print("FAIL memory pc trial "); hex(g->p.pc); hex(i); emit('\n');
                for (;;) {}
            }
            for (unsigned j=0;j<16;j++) {
                Word a=j==15 ? output.flags : output.r[j];
                Word b=j==15 ? g->expected[i].state.flags : g->expected[i].state.r[j];
                if (a!=b) {
                    print("FAIL pc op trial reg ARM C ");
                    hex(g->p.pc); hex(g->p.op); hex(i); hex(j); hex(a); hex(b);
                    emit('\n');
                    for (;;) {}
                }
            }
        }
    }
    hex(k); print("sites verified\ndone\n");
    for (;;) {}
}
#endif

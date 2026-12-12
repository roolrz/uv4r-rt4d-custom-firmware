/* A local loop with two 80-sample halves per block. No radio or file I/O. */
#include <stdint.h>
#ifdef MODULE_ABI
#include "vocoder.h"
#endif
#ifdef LIFTED
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
static uint8_t mem[0xa00000];
static U hits[0xc0000/4];
static Cpu cpu = {.memory=mem, .size=sizeof mem, .cpsr=0xd3};
#define GET(a) read_mem(&cpu,a,2)
#define PUT(a,v) write_mem(&cpu,a,v,2)
static void emit(char c) { putchar(c); }
static unsigned call(U pc,U a,U b,U c,U d,U e,U f,U g,U h)
{
    cpu.r[0]=a; cpu.r[1]=b; cpu.r[2]=c; cpu.r[3]=d;
    cpu.r[13]=0x600000; cpu.r[14]=0x8000;
    write_mem(&cpu,0x600000,e,4); write_mem(&cpu,0x600004,f,4);
    write_mem(&cpu,0x600008,g,4); write_mem(&cpu,0x60000c,h,4);
    cpu.pc=pc;
#ifdef RUN_BLOCKS
    run_until(&cpu,0x8000,10000000);
#else
    unsigned budget=10000000;
    while (!cpu.stop && cpu.pc!=0x8000) {
        cpu.site=cpu.pc;
        if (!budget--) { fault(&cpu,STEP_LIMIT,cpu.pc); break; }
        if (cpu.pc<sizeof hits) hits[cpu.pc/4]++;
        execute_one(&cpu);
    }
#endif
    if (cpu.stop || cpu.r[13]!=0x600000) {
        fprintf(stderr,"entry %x site %x stop %u detail %x\n",pc,cpu.site,cpu.stop,cpu.detail);
        exit(1);
    }
    return cpu.r[0];
}
#else
#define GET(a) (*(volatile uint16_t *)(a))
#define PUT(a,v) (GET(a)=(v))
static void emit(char c) { *(volatile uint32_t *)0x101f1000=c; }
typedef unsigned (*Routine)(unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned);
#define call(pc,...) ((Routine)pc)(__VA_ARGS__)
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n b main\n");
#endif

static void dump(unsigned base,unsigned count)
{
    for (unsigned j=0; j<count; j++) {
        unsigned x=GET(base+2*j);
        for (int k=12;k>=0;k-=4) emit("0123456789abcdef"[(x>>k)&15]);
    }
    emit(' ');
}

int main(void)
{
    enum { ENC=0x43308c, DEC=0x430ad8, TX=0x430a34, RX=0x42f8dc,
           SRC=0x500000, DEST=0x501000, BITS=0x502000, WIRE=0x503000,
           RECOVERED=0x504000, REPORT=0x505000 };
#ifdef LIFTED
    load_constants(&cpu);
#endif
    for (unsigned i=0; i<0x11bd0; i+=2) PUT(0x400020+i,GET(0x15bbf8+i));
    /* Exercise the same core in both observed RAM table states. */
    for (unsigned initialized=0;initialized<=1;initialized++) {
        if (initialized) call(0x276e8,0,0,0,0,0,0,0,0);
        dump(0x411500,16);
        emit('\n');
#ifdef MODULE_ABI
        encoder_init((uint8_t *)ENC,1,1);
        decoder_init((uint8_t *)DEC,1);
        voice_init((VoiceBlock *)TX,1);
        voice_init((VoiceBlock *)RX,1);
#else
        call(0x10e54,ENC,1,1,0,0,0,0,0);
        call(0x112d0,DEC,1,0,0,0,0,0,0);
        call(0x26cc8,TX,1,0,0,0,0,0,0);
        call(0x26cc8,RX,1,0,0,0,0,0,0);
#endif
        dump(ENC,2928);
        dump(DEC,1014);
        emit('\n');
        unsigned rng=987654;
        for (unsigned i=0; i<20; i++) {
            for (unsigned j=0; j<160; j++) {
                rng=rng*1664525u+1013904223u;
                int sample=i<2 ? 0 : i<12 ? (int)(j%32)*512-8192 : (int)(rng>>18)-8192;
                PUT(SRC+2*j,sample);
            }
            unsigned flags=GET(0x401466);
#ifdef MODULE_ABI
            for(int phase=0;phase<2;phase++)
                codec_encode((uint16_t *)BITS,0,(uint16_t *)SRC+80*phase,80,flags,phase,8192,(uint8_t *)ENC);
            dump(BITS,49);
            voice_encode((uint16_t *)WIRE,(uint16_t *)BITS,0,(VoiceBlock *)TX);
            dump(WIRE,72);
            voice_decode((uint16_t *)RECOVERED,0,(int16_t *)WIRE,1,0,(VoiceBlock *)RX);
#else
            call(0x10c34,BITS,0,SRC,80,flags,0,8192,ENC);
            call(0x10c34,BITS,0,SRC+160,80,flags,1,8192,ENC);
            dump(BITS,49);
            call(0x26cf0,WIRE,BITS,0,TX,0,0,0,0);
            dump(WIRE,72);
            call(0x26370,RECOVERED,0,WIRE,1,0,RX,0,0);
#endif
            dump(RECOVERED,49);
            /* The unpacker can reuse its input, compare before synthesis. */
            for (unsigned j=0;j<49;j++) {
                if (GET(BITS+2*j)!=GET(RECOVERED+2*j)) {
                    emit('F'); emit('A'); emit('I'); emit('L'); emit('\n');
                    return 1;
                }
            }
#ifdef MODULE_ABI
            voice_report((VoiceBlock *)REPORT,(VoiceBlock *)RX);
            codec_report((uint8_t *)DEC,(VoiceBlock *)REPORT);
            for(int phase=0;phase<2;phase++)
                codec_decode((int16_t *)DEST+80*phase,80,(uint16_t *)RECOVERED,0,0,phase,(uint8_t *)DEC);
#else
            call(0x26b44,REPORT,RX,0,0,0,0,0,0);
            call(0x110f4,DEC,REPORT,0,0,0,0,0,0);
            call(0x11148,DEST,80,RECOVERED,0,0,0,DEC,0);
            call(0x11148,DEST+160,80,RECOVERED,0,0,1,DEC,0);
#endif
            dump(DEST,160);
            dump(ENC,2928);
            dump(DEC,1014);
            dump(TX,34);
            dump(RX,34);
            emit('\n');
        }
        /* Keep the independent width and filter probes after the PCM loop. */
        for (unsigned profile=0;profile<=1;profile++) {
            for (int level=-1;level<=5;level++) {
                call(0x11aac,REPORT,profile,level,0,0,0,0,0);
                dump(REPORT,13);
                PUT(REPORT+26,call(0x11a9c,REPORT,0,0,0,0,0,0,0));
                PUT(REPORT+28,call(0x11aa4,REPORT,0,0,0,0,0,0,0));
                dump(REPORT+26,2);
                emit('\n');
            }
        }
        for (unsigned n=76;n<=84;n++) {
            for (unsigned j=0;j<n;j++) PUT(SRC+2*j,j&1 ? 0x8000 : 0x7fff);
            call(0x1d52c,ENC,DEST,SRC,n,0,0,0,0);
            dump(DEST,n);
            dump(ENC,12);
            emit('\n');
        }
        for (unsigned order=5;order<=7;order+=2) {
            unsigned n=1u<<order;
            for (unsigned k=0;k<32;k++) {
                for (unsigned j=0;j<2*n;j++) {
                    rng=rng*1664525u+1013904223u;
                    unsigned x=k==0 ? 0 : k==1 ? 0x8000 : rng>>(16+(k&15));
                    PUT(SRC+2*j,x);
                }
                PUT(REPORT,3);
                PUT(REPORT+2,0);
                call(0x16cd4,DEST,SRC,2*n,REPORT,0,0,0,0);
                dump(REPORT,2);
                dump(DEST,2*n);
                PUT(REPORT,call(0x2431c,SRC,3,order,0,0,0,0,0));
                dump(REPORT,1);
                dump(SRC,2*n);
                emit('\n');
            }
        }
    }
#ifdef LIFTED
    for (unsigned i=0;i<sizeof hits/sizeof *hits;i++)
        if (hits[i]) fprintf(stderr,"%x\t%u\n",i*4,hits[i]);
#endif
    emit('d'); emit('o'); emit('n'); emit('e'); emit('\n');
#ifndef LIFTED
    for (;;) {}
#endif
    return 0;
}

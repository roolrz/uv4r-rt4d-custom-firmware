/* Same deterministic inputs for stock ARM, and portable C on the host. */
#include "voice.h"
#ifdef NATIVE_VOICE
#include <stdio.h>
static void emit(char c) { putchar(c); }
#else
static void emit(char c) { *(volatile uint32_t *)0x101f1000=c; }
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n b main\n");
#endif

static uint32_t rng=0x794b1234;
static uint32_t next(void)
{
    rng^=rng<<13;
    rng^=rng>>17;
    rng^=rng<<5;
    return rng;
}

static uint32_t digest=2166136261u;
static void mix(unsigned x) { digest=(digest^x)*16777619u; }

int main(void)
{
#ifndef NATIVE_VOICE
    for (unsigned i=0; i<0x11bd0; i+=4)
        *(volatile uint32_t *)(0x400020+i)=*(volatile uint32_t *)(0x15bbf8+i);
#endif
    VoiceBlock tx,rx;
    voice_init(&tx,1);
    voice_init(&rx,1);
    for (int k=0; k<8192; k++) {
        int width=1+k%7, mode=(k/7)%7;
        unsigned level=(1u<<width)-1;
        uint16_t input[49], wire[72], output[49];
        int16_t soft[72];
        for (int j=0; j<49; j++) {
            input[j]=next()&1;
            output[j]=0xaaaa;
        }
        mix(voice_encode(wire,input,mode,&tx));
        if (k%83==1) voice_reference(wire,0,1);
        for (int j=0; j<72; j++) {
            mix(wire[j]);
            soft[j]=(k%3 && k%83!=1) ? next()&level : wire[j]*level;
        }
        mix(voice_decode(output,mode,soft,width,k%101==0 ? 4 : 0,&rx));
        for (int j=0; j<49; j++) mix(output[j]);
        for (unsigned j=0; j<sizeof rx; j++) mix(((const uint8_t *)&rx)[j]);
        if (k%256==255) {
            for (int j=28; j>=0; j-=4) emit("0123456789abcdef"[(digest>>j)&15]);
            emit('\n');
        }
    }
    emit('d'); emit('o'); emit('n'); emit('e'); emit('\n');
#ifndef NATIVE_VOICE
    for (;;) {}
#endif
    return 0;
}

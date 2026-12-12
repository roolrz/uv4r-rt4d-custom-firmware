#include "m17_rx.h"
#include "receive.h"
#include <string.h>
#include <stdio.h>
#ifndef ARM_TEST
#include <stdlib.h>
static int16_t data[1200];
#else
#define data ((int16_t *)0x500000)
extern void compact_samples(int16_t *);
__asm__(".global _start\n_start:\n ldr sp, =0x600000\n bl main\n b .\n");
#endif
static M17Rx rx;
static unsigned enabled;
static void out(char c)
{
#ifdef ARM_TEST
    *(volatile unsigned *)0x101f1000=c;
#else
    putchar(c);
#endif
}
static void hex(unsigned n,unsigned digits)
{
    while(digits) out("0123456789abcdef"[(n>>(4*--digits))&15]);
}
static void result(uint16_t sync,const uint8_t *p)
{
    hex(sync,4);
    for(unsigned i=0;i<M17_PAYLOAD;i++) hex(p[i],2);
}
void observe_rx(const int16_t *samples)
{
    if(enabled) m17_feed(&rx,samples,BLOCK,result);
}
int main(void)
{
#ifdef ARM_TEST
    memcpy((void *)0x400020,(void *)0x15bbf8,0x11bd0);
    unsigned trials=data[0];
    enabled=data[1];
#else
    uint16_t header[2];
    if(fread(header,2,2,stdin)!=2) return 1;
    unsigned trials=header[0];
    enabled=header[1];
#endif
    for(unsigned t=0;t<trials;t++) {
        /* Final four windows form one continuous capture. */
        if(t+4<=trials) {
            memset(&rx,0,sizeof rx);
            rx.center=1600;
            rx.inverted=t&1;
        }
#ifdef ARM_TEST
        const int16_t *src=data+2+t*1200;
#else
        if(fread(data,2,1200,stdin)!=1200) return 1;
        const int16_t *src=data;
#endif
        out('F');
        for(unsigned k=0;k<1200;k+=BLOCK) {
#ifdef ARM_TEST
            int16_t buf[2*BLOCK];
            for(unsigned i=0;i<BLOCK;i++) {
                buf[2*i]=src[k+i];
                buf[2*i+1]=0x5555;
            }
            compact_samples(buf);
#else
            /* The host deliberately splits each block at a changing phase. */
            unsigned split=(k/5+t)%BLOCK;
            m17_feed(&rx,src+k,enabled?split:0,result);
            m17_feed(&rx,src+k+split,enabled?BLOCK-split:0,result);
#endif
        }
        out('\n');
#ifdef ARM_TEST
        out('D');
        unsigned cursor=*(volatile uint16_t *)0x419fca;
        hex(cursor,4);
        for(unsigned j=0;j<1200;j++) hex(((volatile uint16_t *)0x418ee8)[(cursor+960+j)%2160],4);
        out('\n');
#endif
    }
    out('d'); out('o'); out('n'); out('e'); out('\n');
    return 0;
}

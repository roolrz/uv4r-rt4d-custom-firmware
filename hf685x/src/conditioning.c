/* 0x1d41c. Two cascaded difference filters. The feedback states use
 * modulo-2^32 arithmetic. Only the final PCM conversion saturates. */
#include <stdint.h>

static inline __attribute__((always_inline)) uint32_t q15(uint32_t x,int coefficient)
{
    return (uint32_t)(((int64_t)(int32_t)x*coefficient)>>15);
}

void codec_filter(const uint32_t *in,uint32_t *out,uint32_t *state,int count)
{
    uint32_t x1=state[0], delay=state[1], a1=state[2], y1=state[3];
    uint32_t a2=state[4], y2=state[5];
    for (int i=0;i<count;i++) {
        uint32_t x=in[i];
        uint32_t a=x-x1+q15(delay,30891);
        uint32_t y=a-2*a1+a2+2*q15(y1,31776)-q15(y2,30895);
        out[i]=y;
        x1=x;
        delay=a;
        a2=a1;
        a1=a;
        y2=y1;
        y1=y;
    }
    state[0]=x1;
    state[1]=delay;
    state[2]=a1;
    state[3]=y1;
    state[4]=a2;
    state[5]=y2;
}

/* The caller limits each half to 76..84 samples. */
void codec_condition(void *state,uint16_t *out,const uint16_t *in,int count)
{
    uint32_t work[84];
    for (int i=0;i<count;i++) work[i]=(uint32_t)(int16_t)in[i]<<14;
    codec_filter(work,work,state,count);
    for (int i=0;i<count;i++) {
        int x=(int32_t)q15(work[i],30890);
        int y;
        __asm__("qadd %0,%1,%1\n\tqdadd %0,%2,%0"
                : "=&r"(y) : "r"(x), "r"(32768) : "cc");
        out[i]=y>>16;
    }
}

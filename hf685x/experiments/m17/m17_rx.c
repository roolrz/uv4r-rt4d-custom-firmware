#include "m17_rx.h"

/* 5 samples per symbol, alpha 0.5, Q12 RRC / 5. Symmetric about tap 20. */
static int matched(M17Rx *s,int sample)
{
    static const int16_t taps[]={-8,-5,4,12,12,2,-11,-16,-4,19,35,22,-28,-95,
                                 -132,-87,72,328,617,845,931};
    unsigned a=s->head,b=a? a-1:40;
    s->raw[a]=sample;
    s->head=a? a-1:40;
    int sum=0;
    for(unsigned i=0;i<20;i++) {
        sum+=taps[i]*(s->raw[a]+s->raw[b]);
        a=a==40?0:a+1;
        b=b?b-1:40;
    }
    return (sum+taps[20]*s->raw[a])/4096;
}

static void search(M17Rx *s)
{
    /* The two sync patterns differ only in polarity. */
    int dot=0;
    uint32_t energy=0;
    unsigned j=s->phase;
    for(unsigned i=0;i<8;i++) {
        int y=s->filtered[j];
        dot+=((M17_LSF>>(2*i))&2)?-y:y;
        energy+=y*y;
        j=j>=5?j-5:j+35;
    }
    /* Samples are clipped to 13 signed bits. Scale both terms before
     * division so the normalized correlation fits ARM 32-bit arithmetic. */
    unsigned mag=dot<0?-dot:dot;
    unsigned score=mag>=8*24 ? (mag*mag)/((energy+127)/128) : 0;
    if(score>=960 && score>s->peak) {
        s->peak=score;
        s->age=0;
        s->level=mag/8;
        s->sync=dot>0?M17_LSF:M17_STREAM;
    } else if(s->peak && ++s->age==2) {
        s->wait=3;
        s->symbols=s->peak=0;
    }
}

void m17_feed(M17Rx *s,const int16_t *in,size_t n,M17Frame frame)
{
    for(size_t i=0;i<n;i++) {
        int sample=(int)in[i]-s->center;
        if(s->inverted) sample=-sample;
        if(sample>4095) sample=4095;
        if(sample< -4095) sample=-4095;
        int y=matched(s,sample);
        s->phase=(s->phase+1)%40;
        s->filtered[s->phase]=y;
        if(!s->wait) { search(s); continue; }
        if(--s->wait) continue;
        int mag=y<0?-y:y;
        unsigned dibit=(y<0?2u:0u)|(3*mag>2*s->level);
        unsigned byte=s->symbols/4;
        if(!(s->symbols%4)) s->payload[byte]=0;
        s->payload[byte]=(s->payload[byte]<<2)|dibit;
        if(++s->symbols==4*M17_PAYLOAD) frame(s->sync,s->payload);
        else s->wait=5;
    }
}

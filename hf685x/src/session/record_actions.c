#include "service_pc.h"
#include "session.h"
#include <stdint.h>
#include <string.h>

#define TWO(fn,a,b) r->service(fn,a,b,0,0)
#define ONE(fn,a) TWO(fn,a,0)
#define RUN(fn) ONE(fn,0)

static unsigned word(const uint8_t *p)
{
    return p[0]+256u*p[1];
}

static unsigned frequency(const uint8_t *p)
{
    return word(p)|(uint32_t)word(p+2)<<16;
}

static void phases(Session *s,unsigned value)
{
    s->phases[0]=s->phases[1]=value;
}

static void bandwidth(Session *s,unsigned value)
{
    s->records->width=value;
    if(value<4) s->router->service(PC_RF_SET_WIDTH,value<2?1:3,2,0,0);
}

static void receive_path(Session *s,const uint8_t *p,int staged)
{
    Router *r=s->router;
    ParameterRecords *t=s->records;
    s->phase_mode=5;
    ONE(PC_AUDIO_STREAM_MAP,1);
    t->counter=0;
    TWO(PC_RF_SET_CORRECTION,word(p+4),2);
    unsigned hz=frequency(p);
    s->low_band=hz<300000000;
    TWO(PC_RF_SET_TX_FREQ,hz,2); ONE(PC_RF_SET_POWER,word(p+6));
    memcpy(t->bank[s->low_band]+16,p+4,2);
    bandwidth(s,word(p+8));
    t->mode_word=word(p+10); t->data_word=frequency(p+12);
    t->first=word(p+16); t->second=word(p+18);
    RUN(0x4e410);
    s->audio_rx=1; s->audio_tx=0;
    RUN(PC_RF_ANALOG); phases(s,4);
    TWO(PC_AUDIO_STREAM_MAP,2,24000); ONE(PC_AUDIO_STREAM_MAP,3);
    ONE(0x4beac,2); RUN(0x4a300); RUN(PC_AUDIO_SET_GATE0);
    if(staged) TWO(PC_AUDIO_STREAM,0,8000);
    RUN(PC_AUDIO_SET_GATE3);
}

static void transmit_path(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    ParameterRecords *t=s->records;
    TWO(PC_AUDIO_STREAM_MAP,0,24000);
    unsigned hz=frequency(p);
    if(r->secondary_status!=3) {
        s->low_band=hz<300000000;
        TWO(PC_RF_SET_CORRECTION,word(p+4),2);
        p+=2;
    }
    TWO(PC_RF_SET_RX_FREQ,hz,2); ONE(PC_RF_NOOP,word(p+4));
    bandwidth(s,word(p+6));
    t->output=0; s->phase_mode=5; s->audio_tx=2;
    RUN(0x4e410); RUN(PC_RF_ANALOG); TWO(0x4c61c,127,127);
    ONE(0x4b35c,2); RUN(PC_AUDIO_SET_GATE1); TWO(PC_AUDIO_STREAM_MAP,2,8000);
    ONE(PC_AUDIO_STREAM_MAP,3); RUN(PC_AUDIO_SET_GATE2);
    r->service(PC_TIMER_ARM_HANDLE,s->monitor_timer,0x55238,150,0);
    phases(s,1);
}

static void digital_output(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    ParameterRecords *t=s->records;
    TWO(PC_AUDIO_STREAM_MAP,0,24000);
    unsigned mode=r->secondary_status;
    if(mode>=2 && mode<=4) {
        t->frequency=frequency(p);
        if(mode==2) {
            s->low_band=t->frequency<300000000;
            TWO(PC_RF_SET_CORRECTION,word(t->bank[s->low_band]+16),2);
            p+=2;
        }
        TWO(PC_RF_SET_RX_FREQ,t->frequency,1);
        if(mode!=4) ONE(PC_RF_NOOP,word(p+4));
        t->width=word(p+6); TWO(PC_RF_SET_WIDTH,1,1);
        t->selector=word(p+8); t->subtype=word(p+10);
    }
    s->phase_mode=4; t->encoding=2;
    TWO(0x4c61c,127,127); RUN(PC_RF_DIGITAL); ONE(0x4b35c,1);
    s->audio_tx=1; RUN(0x4e400); phases(s,1);
    RUN(PC_AUDIO_CLEAR_GATE0); RUN(PC_AUDIO_SET_GATE1);
    s->phase_index=(s->phase_index+1)&1;
    RUN(0x4e438);
}

static void digital_input(Session *s,const uint8_t *p,int both)
{
    Router *r=s->router;
    ParameterRecords *t=s->records;
    RUN(0x4e400); RUN(0x4ae70);
    s->phase_mode=4; t->counter=0;
    unsigned hz=frequency(p);
    s->low_band=hz<300000000;
    TWO(PC_RF_SET_CORRECTION,word(t->bank[s->low_band]+16),2);
    TWO(PC_RF_SET_CORRECTION,word(p+4),1); TWO(PC_RF_SET_TX_FREQ,hz,1); ONE(PC_RF_SET_POWER,word(p+6));
    t->width=word(p+8); TWO(PC_RF_SET_WIDTH,3,1);
    t->live_scale=word(p+10); t->scale_b=word(p+12); t->selector=word(p+14);
    t->encoding=2; RUN(PC_RF_DIGITAL); s->phase_index=0;
    if(both) phases(s,5);
    else if(t->selector==1) phases(s,4);
    else if(!t->selector) { s->phases[0]=5; s->phases[1]=0; }
    t->dual=both; t->buffer=both?0x400db8:0x400e90;
    ONE(0x4beac,1); TWO(PC_AUDIO_STREAM_MAP,2,24000); ONE(PC_AUDIO_STREAM_MAP,3); RUN(PC_AUDIO_SET_GATE0);
}

int session_action(Session *s,unsigned id,const uint8_t *m,unsigned size)
{
    if(!s->records || !s->book || !s->book->config || s->book->size<CONFIG_SIZE ||
       !m || size<12) return 0;
    Router *r=s->router;
    const uint8_t *p=m+10;
    switch(id) {
    case 0x11fa: if(size<20) return 0; transmit_path(s,p); break;
    case 0x11fb:
        RUN(PC_AUDIO_OUTPUT_OFF); RUN(PC_AUDIO_CLEAR_GATE2); RUN(0x4ae70); ONE(PC_AUDIO_CLEAR_FLAGS,1);
        phases(s,0); s->audio_tx=0; break;
    case 0x11fe:
        if(size<30) return 0;
        receive_path(s,p,m==s->records->action); break;
    case 0x11fc: case 0x1203: case 0x120c: case 0x120e:
        if(size<26) return 0;
        if(m!=s->records->action) r->auxiliary=id==0x1203;
        digital_input(s,p,id==0x120c || id==0x120e); break;
    case 0x11ff: case 0x11fd: case 0x120d: case 0x120f:
        if(id!=0x11ff && m!=s->records->action) r->auxiliary=0;
        ONE(PC_AUDIO_STREAM_MAP,6); RUN(0x4a8f4); RUN(PC_AUDIO_CLEAR_GATE0); RUN(PC_AUDIO_CLEAR_GATE3);
        if(id==0x11ff) ONE(PC_AUDIO_CLEAR_AUX_FLAGS,1);
        else {
            RUN(PC_AUDIO_CLEAR_GATE3); RUN(PC_AUDIO_CLEAR_GATE0); RUN(0x4a8f4);
            s->records->dual=s->book->config[111];
        }
        phases(s,0); s->audio_rx=0; break;
    case 0x1136: case 0x1200:
        if(size<24) return 0;
        if(id==0x1136) session_stop_receiver(s);
        digital_output(s,p); break;
    case 0x1137: case 0x1201:
        phases(s,0); s->audio_tx=0;
        if(id==0x1137) ONE(0x5d5b0,1);
        break;
    default: return 0;
    }
    return 1;
}

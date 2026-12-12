#include "timer_ops.h"
#include "service_pc.h"
#include "indicators.h"

#define PULSE_CLOCK_HZ 26000000u
#define DUTY_SCALE 1000u
#define OUTPUT0_MASK (1u << 0)
#define OUTPUT1_MASK (1u << 1)

static void arm_cycle(Service emit,unsigned handle,unsigned duration)
{
    emit(PC_TIMER_CONTROL,handle,TIMER_SET_PERIOD,duration,0);
    emit(PC_TIMER_START,handle,0,0,0);
}

static void tick(Indicators *s,Service emit)
{
    for(unsigned i=0;i<2;i++) {
        FlashCycle *f=&s->cycle[i];
        if(f->flashing!=1) continue;
        unsigned duration=s->output[i]==1?f->off_time:f->on_time;
        s->output[i]^=1;
        /* 0x47b84 and 0x47bc0 both load +24, even for output zero. */
        arm_cycle(emit,s->cycle[1].timer,duration);
    }
}

static void set_outputs(Indicators *s,Service emit,unsigned mask,unsigned enabled,
                        unsigned on,unsigned off,unsigned flashing)
{
    for(unsigned i=0;i<2;i++) if(mask&(1u<<i)) {
        FlashCycle *f=&s->cycle[i];
        if(!enabled && f->flashing==1) emit(PC_TIMER_STOP,f->timer,0,0,0);
        s->output[i]=enabled;
        f->flashing=enabled && flashing;
        if(f->flashing) {
            f->on_time=on;
            f->off_time=off;
            arm_cycle(emit,f->timer,on);
        }
    }
}

int indicator_service(Indicators *s,Service emit,unsigned entry,unsigned a,unsigned b,unsigned c)
{
    if(!s || !emit) return 0;
    unsigned mask,period=0;
    switch(entry) {
    case PC_IND_TICK: tick(s,emit); return 1;
    case PC_IND_FLASH: set_outputs(s,emit,a,1,b,c,1); return 1;
    case PC_IND_OFF: set_outputs(s,emit,a,0,0,0,0); return 1;
    case PC_IND_OUTPUT0: mask=OUTPUT0_MASK; break;
    case PC_IND_OUTPUT1: case PC_IND_OUTPUT1_ALIAS1: case PC_IND_OUTPUT1_ALIAS2: mask=OUTPUT1_MASK; break;
    case PC_IND_BOTH_500: mask=OUTPUT0_MASK|OUTPUT1_MASK; period=500; break;
    case PC_IND_OUTPUT0_250: case PC_IND_OUTPUT0_250_ALIAS: mask=OUTPUT0_MASK; period=250; break;
    case PC_IND_BOTH: mask=OUTPUT0_MASK|OUTPUT1_MASK; break;
    case PC_IND_OUTPUT0_500: mask=OUTPUT0_MASK; period=500; break;
    case PC_IND_OUTPUT0_200: mask=OUTPUT0_MASK; period=200; break;
    case PC_IND_OUTPUT1_200: mask=OUTPUT1_MASK; period=200; break;
    case PC_IND_PULSE: {
        /* Pulse output. Preserve the 32-bit product and the 999 cap. */
        if(!b || !c) emit(PC_PULSE_STOP,a,0,0,0);
        else {
            unsigned ticks=PULSE_CLOCK_HZ/b;
            emit(PC_PULSE_CONFIGURE,a,ticks,ticks*(c<DUTY_SCALE?c:DUTY_SCALE-1)/DUTY_SCALE,0);
            emit(PC_PULSE_START,a,0,0,0);
        }
        return 1;
    }
    default: return 0;
    }
    set_outputs(s,emit,mask,a==1,period,period,period!=0);
    return 1;
}

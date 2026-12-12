#include "service_pc.h"
#include "radio_controls.h"

/* Register values copied from the decoded scripts. Analog and digital
 * identify the selected path, not the meaning of individual vendor bits. */
#define RF_CLEAR_OUTPUTS_TEXT 0xd27c6
#define RF_TRIM_CENTER        512u
#define RF_REFERENCE_HZ       435000u
#define RF_REG_GAIN           10
#define RF_REG_CONTROL        48
#define RF_REG_MODE           51
#define RF_REG_DIGITAL_SETUP  68
#define RF_MODE_DIGITAL       0x45f5
#define RF_MODE_ANALOG        0x44a5
#define RF_DIGITAL_SETUP      0x08ff
#define RF_WIDTH_MASK         0x3000
#define RF_GAIN_MASK          0x3fu
#define RF_ALT_REG_GAIN       54
#define RF_ALT_GAIN_MASK      0xff00
#define RF_ALT_REG_WIDTH      67
#define RF_ALT_WIDTH_LARGE    0x3028
#define RF_ALT_WIDTH_SMALL    0x3048
#define RF_ALT_WIDTH_SMALL_V0 0x3648
#define RF_SCRIPT_SPECIAL     256
#define RF_SCRIPT_END         512

#define EVENT(pc,a,b) emit(pc,a,b,0,0)
#define RUN(pc) EVENT(pc,0,0)

/* 0x49510 and 0x49580 use unsigned division on the input frequency and
 * signed division on the wrapped 32-bit product. */
static unsigned corrected(const RadioControls *s,unsigned hz)
{
    uint32_t product=(s->common-RF_TRIM_CENTER)*(s->variant==1?16u:4u)*(hz/RF_REFERENCE_HZ);
    return hz+(int32_t)product/1000;
}

static int alternate_bus(const RadioControls *s)
{
    return s->variant==0 || s->variant==2 || s->variant==3;
}

static unsigned acquire(const RadioControls *s,Service emit)
{
    unsigned lock=s->lock[alternate_bus(s)];
    EVENT(PC_MUTEX_TAKE,lock,UINT32_MAX);
    return lock;
}

static void switch_mode(RadioControls *s,Service emit,int digital)
{
    s->digital=digital;
    if(s->variant>3) return;
    unsigned lock=acquire(s,emit);
    if(s->variant==1) {
        EVENT(PC_RF_WRITE,RF_REG_MODE,digital?RF_MODE_DIGITAL:RF_MODE_ANALOG);
        if(digital) EVENT(PC_RF_WRITE,RF_REG_DIGITAL_SETUP,RF_DIGITAL_SETUP);
    } else {
        if(s->variant) RUN(digital?PC_RF_ALT_DIGITAL:PC_RF_ALT_ANALOG);
        if(digital) {
            static const uint8_t reg[]={40,41,52,53,78,79,84,85,120,117};
            static const uint8_t index[]={0,1,2,3,6,7,8,9,14,13};
            for(unsigned i=0;i<sizeof reg;i++) EVENT(PC_RF_ALT_WRITE,reg[i],s->registers[index[i]]);
        }
        RUN(PC_RF_ALT_FINISH_MODE);
    }
    EVENT(PC_MUTEX_GIVE,lock,0);
}

static int set_width(RadioControls *s,Service emit,unsigned width,unsigned mode)
{
    if(mode==1) width=3;
    if(alternate_bus(s)) {
        s->width=width;
        unsigned lock=acquire(s,emit);
        unsigned value=s->width>1 ? RF_ALT_WIDTH_LARGE :
                       s->variant ? RF_ALT_WIDTH_SMALL : RF_ALT_WIDTH_SMALL_V0;
        EVENT(PC_RF_ALT_WRITE,RF_ALT_REG_WIDTH,value);
        EVENT(PC_MUTEX_GIVE,lock,0);
        return 1;
    }
    if((width!=1 && width!=3) || (mode!=1 && mode!=2)) return 0;
    unsigned lock=acquire(s,emit);
    s->width=width;
    if(width==1) s->control&=~RF_WIDTH_MASK;
    else s->control|=RF_WIDTH_MASK;
    EVENT(PC_RF_WRITE,RF_REG_CONTROL,s->control);
    unsigned table=mode==1?2:width==3;
    unsigned i=0;
    const unsigned count=sizeof s->script[0]/sizeof s->script[0][0];
    for(;i<count;i++) {
        unsigned reg=s->script[table][i][0],value=s->script[table][i][1];
        if(reg==RF_SCRIPT_END) break;
        if(reg==RF_SCRIPT_SPECIAL) EVENT(PC_RF_SCRIPT_SPECIAL,value,0);
        else EVENT(PC_RF_WRITE,reg,value);
    }
    EVENT(PC_MUTEX_GIVE,lock,0);
    return i<count;
}

int radio_control(RadioControls *s,Service emit,unsigned entry,unsigned a,unsigned b)
{
    unsigned lock;
    switch(entry) {
    case PC_RF_UPDATE_FLAGS:
        if(b==1) s->flags|=a;
        else s->flags&=~a;
        break;
    case PC_RF_MARK_STARTED: s->started=1; break;
    case PC_RF_SET_OPTION: s->option=a; break;
    case PC_RF_NOOP: break;
    case PC_RF_SET_CORRECTION:
        if(b==1) s->extra=a;
        else s->common=a;
        break;
    case PC_RF_SET_TRIM: s->trim=a; break;
    case PC_RF_SET_TX_FREQ:
        s->tx=corrected(s,a);
        if(b==1) s->tx+=4u*(s->extra-RF_TRIM_CENTER);
        break;
    case PC_RF_SET_RX_FREQ: s->rx=corrected(s,a); break;
    case PC_RF_CLEAR_GAIN: case PC_RF_SET_POWER:
        lock=acquire(s,emit);
        if(entry==PC_RF_SET_POWER) s->power=a;
        else a=0;
        if(alternate_bus(s)) EVENT(PC_RF_ALT_WRITE,RF_ALT_REG_GAIN,s->base|((a<<6)&RF_ALT_GAIN_MASK));
        else {
            unsigned value=(s->gain&~RF_GAIN_MASK)|(a>>4);
            s->gain=value;
            EVENT(PC_RF_WRITE,RF_REG_GAIN,value);
        }
        EVENT(PC_MUTEX_GIVE,lock,0);
        break;
    case PC_RF_SET_WIDTH: return set_width(s,emit,a,b);
    case PC_RF_ANALOG: case PC_RF_DIGITAL: switch_mode(s,emit,entry==PC_RF_DIGITAL); break;
    case PC_RF_CLEAR_OUTPUTS:
        if(EVENT(PC_SERIAL_DEBUG,1,0)) EVENT(PC_FRAME_LOG,RF_CLEAR_OUTPUTS_TEXT,0);
        lock=acquire(s,emit);
        if(!alternate_bus(s)) EVENT(PC_PIN_WRITE,36,0);
        EVENT(PC_PIN_WRITE,130,0); EVENT(PC_PIN_WRITE,133,0);
        if(alternate_bus(s)) EVENT(PC_PIN_WRITE,36,0);
        else { s->control&=~32; EVENT(PC_RF_WRITE,RF_REG_CONTROL,s->control); }
        EVENT(PC_MUTEX_GIVE,lock,0);
        break;
    default: return 0;
    }
    return 1;
}

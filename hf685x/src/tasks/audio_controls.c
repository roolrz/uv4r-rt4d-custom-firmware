#include "service_pc.h"
#include "audio_controls.h"

#define AUDIO_BANK_BYTES 10
#define AUDIO_PLAY_EVENT 0x42254c
#define AUDIO_CTRL_RATE 3
#define AUDIO_CTRL_FORMAT 4
#define AUDIO_CTRL_PLAY 9
#define AUDIO_DEFAULT_LEVEL 25
#define AUDIO_TX_EXT_FIRST 30
#define AUDIO_TX_EXT_LAST 39
#define AUDIO_LEVEL_SHIFT 18
#define AUDIO_RX_GAIN_SHIFT 2
#define AUDIO_RX_GAIN_MASK (0x1fu << AUDIO_RX_GAIN_SHIFT)
#define AUDIO_TX_GAIN_SHIFT 20
#define AUDIO_TX_COARSE_SHIFT 27

/* Preserve the original unmasked inserts, even for out-of-range bytes. */
static uint32_t set_level(uint32_t reg,uint32_t level)
{
    return (reg & ((1u << AUDIO_LEVEL_SHIFT)-1u)) | (level << AUDIO_LEVEL_SHIFT);
}

static uint32_t set_rx_gain(uint32_t reg,uint32_t gain)
{
    return (reg & ~AUDIO_RX_GAIN_MASK) | (gain << AUDIO_RX_GAIN_SHIFT);
}

static void set_tx_levels(AudioControls *s,const uint8_t *p)
{
    s->tx_level=set_level(s->tx_level,p[2]);
    s->tx_gain=(s->tx_gain & ((1u << AUDIO_TX_GAIN_SHIFT)-1u))
              | ((uint32_t)p[0] << AUDIO_TX_COARSE_SHIFT)
              | ((uint32_t)p[1] << AUDIO_TX_GAIN_SHIFT);
}

/* The original shifted halfword comparison selects bank zero for modes
 * 0, 1 and 4. Each bank owns ten bytes in the live parameter block. */
static unsigned bank(const AudioControls *s)
{
    return s->mode<=1 || s->mode==4?0:AUDIO_BANK_BYTES;
}

static void apply_rx(AudioControls *s,int direct)
{
    if(s->gate[0]==1 || (!direct && s->blocked==1)) return;
    const uint8_t *p=s->levels+bank(s);
    s->rx_level=set_level(s->rx_level,p[9]);
    s->rx_gain=set_rx_gain(s->rx_gain,p[8]);
}

static void apply_tx(AudioControls *s,Service emit)
{
    emit(PC_AUDIO_TX_PREPARE,0,0,0,0);
    if(s->blocked==1) return;
    const uint8_t *p=s->levels+bank(s);
    set_tx_levels(s,p);
}

static void preset(AudioControls *s,unsigned n,unsigned second)
{
    if(n>15) return;
    const uint8_t *p=s->preset[n]+2*second;
    s->levels[9+AUDIO_BANK_BYTES*second]=p[0];
    s->levels[8+AUDIO_BANK_BYTES*second]=p[1];
    apply_rx(s,1);
}

static int valid_tx(unsigned n)
{
    return n<=AUDIO_DEFAULT_LEVEL || (n>=AUDIO_TX_EXT_FIRST && n<=AUDIO_TX_EXT_LAST);
}

static void select_levels(AudioControls *s,Service emit,unsigned a,unsigned b,int tx)
{
    if(tx?(!valid_tx(a) || !valid_tx(b)):(a>AUDIO_DEFAULT_LEVEL || b>AUDIO_DEFAULT_LEVEL)) return;
    for(unsigned i=0;i<2;i++) {
        unsigned n=i?b:a;
        uint8_t *out=s->levels+AUDIO_BANK_BYTES*i;
        if(n==AUDIO_DEFAULT_LEVEL) {
            if(tx) { out[1]=s->codec[2+AUDIO_BANK_BYTES*i]; out[2]=s->codec[3+AUDIO_BANK_BYTES*i]; }
            else preset(s,15,i);
        } else {
            if(n>=AUDIO_TX_EXT_FIRST) n-=AUDIO_TX_EXT_FIRST-AUDIO_DEFAULT_LEVEL;
            unsigned stride=tx?35:25;
            const uint8_t *table=(tx?s->tx_table:s->rx_table)+2*i*stride;
            out[tx?1:8]=table[n];
            out[tx?2:9]=table[n+stride];
        }
    }
    if(tx && s->phase==3) apply_tx(s,emit);
    if(!tx && s->phase==4) apply_rx(s,0);
}

static void pin(AudioControls *s,Service emit,unsigned number,unsigned value)
{
    if(number>199) return;
    if(number<=127) emit(PC_GPIO_WRITE,number,value,0,0);
    else {
        unsigned special=s->variant==0 || s->variant==2 || s->variant==3;
        emit(special?PC_RF_ALT_PIN_WRITE:PC_RF_PIN_WRITE,number&15,value,0,0);
    }
}

/* 0x4764c. The three flag bytes at 0x4178f0 precede the preset table.
 * The handle at 0x422c70 points to the live stream descriptor. */
static void stream_control(AudioControls *s,Service emit,unsigned op,unsigned value)
{
    AudioStream *d=&s->stream;
    unsigned base=bank(s);
    const uint8_t *p=s->levels+base;
    switch(op) {
    case 0:
        if(s->opened && d->input_rate==value) break;
        emit(PC_DEVICE_OPEN,d->input,1,0,0);
        d->input_rate=value;
        emit(PC_DEVICE_CONTROL,d->input,AUDIO_CTRL_RATE,value,0);
        emit(PC_DEVICE_CONTROL,d->input,AUDIO_CTRL_FORMAT,d->format,0);
        s->opened=1;
        break;
    case 2:
        if(s->opened!=1) break;
        if(s->gate[1]==1) {
            emit(PC_AUDIO_GATE1_PREPARE,0,0,0,0);
            emit(PC_AUDIO_GATE1_FINISH,0,0,0,0);
            p+=5;
        } else emit(PC_AUDIO_TX_PREPARE,0,0,0,0);
        set_tx_levels(s,p);
        s->position=d->cursor[0]=d->cursor[1]=0;
        break;
    case 5:
        if(s->playing && d->output_rate==value) break;
        emit(PC_DEVICE_OPEN,d->output,2,0,0);
        d->output_rate=value;
        emit(PC_DEVICE_CALLBACK,d->output,PC_AUDIO_OUTPUT_CALLBACK,0,0);
        emit(PC_DEVICE_CONTROL,d->output,AUDIO_CTRL_RATE,value,0);
        s->playing=0;
        break;
    case 6:
        if(s->playing==1) {
            s->playing=0; s->finished=1;
            emit(PC_DEVICE_CLOSE,d->output,0,0,0);
        }
        break;
    case 7: {
        unsigned level,gain;
        if(s->gate[0]==1) { level=p[4]; gain=p[3]; d->length=2880; }
        else if(s->blocked==1 && s->submode==2) {
            level=s->levels[20]; gain=s->levels[21]; d->length=960;
        } else {
            level=p[9]; gain=p[8];
            /* Both paths reach 0x47970, including the earlier store of 320. */
            d->length=960;
        }
        s->rx_level=set_level(s->rx_level,level);
        s->rx_gain=set_rx_gain(s->rx_gain,gain);
        break;
    }
    case 8:
        if(!s->playing) {
            s->playing=1;
            emit(PC_EVENT_SEND,AUDIO_PLAY_EVENT,1,0,0);
            emit(PC_DEVICE_CONTROL,d->output,AUDIO_CTRL_PLAY,1,0);
        }
        break;
    case 9:
        if(s->playing==1) {
            s->playing=0;
            emit(PC_DEVICE_CONTROL,d->output,AUDIO_CTRL_PLAY,0,0);
            s->finished=1;
        }
        break;
    case 10:
        if(s->playing==1) s->finished=1;
        break;
    }
}

int audio_control(AudioControls *s,Service emit,unsigned entry,unsigned a,unsigned b)
{
    if(!s || !emit) return 0;
    unsigned index;
    switch(entry) {
    case PC_AUDIO_CLEAR_GATE0: s->gate[0]=0; return 1;
    case PC_AUDIO_CLEAR_GATE1: s->gate[1]=0; return 1;
    case PC_AUDIO_NOOP: return 1;
    case PC_AUDIO_CLEAR_GATE2: s->gate[2]=0; return 1;
    case PC_AUDIO_CLEAR_GATE3: s->gate[3]=0; return 1;
    case PC_AUDIO_OUTPUT_ON: case PC_AUDIO_OUTPUT_OFF:
        s->output=entry==PC_AUDIO_OUTPUT_ON;
        pin(s,emit,21,s->output); return 1;
    case PC_AUDIO_SET_FLAGS: case PC_AUDIO_CLEAR_FLAGS: case PC_AUDIO_SET_AUX_FLAGS: case PC_AUDIO_CLEAR_AUX_FLAGS: {
        int aux=entry>=PC_AUDIO_SET_AUX_FLAGS;
        uint16_t *flags=aux?&s->aux_flags:&s->flags;
        if(a && a<=(aux?2u:3u)) {
            unsigned mask=1u<<(a-1);
            if(entry==PC_AUDIO_SET_FLAGS || entry==PC_AUDIO_SET_AUX_FLAGS) *flags|=mask;
            else *flags&=~mask;
        }
        return 1;
    }
    case PC_AUDIO_RX_PRESET: preset(s,a,b!=1); return 1;
    case PC_AUDIO_SET_TX_PAIR0: index=1; break;
    case PC_AUDIO_SET_TX_PAIR1: index=11; break;
    case PC_AUDIO_SET_RX_PAIR0: index=8; break;
    case PC_AUDIO_SET_RX_PAIR1: index=18; break;
    case PC_AUDIO_APPLY_TX: apply_tx(s,emit); return 1;
    case PC_AUDIO_APPLY_RX: apply_rx(s,0); return 1;
    case PC_AUDIO_SELECT_RX: case PC_AUDIO_SELECT_TX:
        if(entry==PC_AUDIO_SELECT_RX?!s->rx_table:!s->tx_table) return 0;
        select_levels(s,emit,a,b,entry==PC_AUDIO_SELECT_TX); return 1;
    case PC_AUDIO_BLOCKED_PRESET:
        if(a>15) a=15;
        s->levels[20]=s->preset[a][4]; s->levels[21]=s->preset[a][5]; return 1;
    case PC_AUDIO_SET_GATE0: case PC_AUDIO_SET_GATE1: case PC_AUDIO_SET_GATE2: case PC_AUDIO_SET_GATE3:
        index=entry==PC_AUDIO_SET_GATE0?0:entry==PC_AUDIO_SET_GATE1?1:entry==PC_AUDIO_SET_GATE2?2:3;
        if(s->gate[index]) return 1;
        s->gate[index]=1;
        if(index&1) s->gate[index^2]=0;
        if(index>=2) s->pending=1;
        stream_control(s,emit,index&1?2:7,0); return 1;
    case PC_PIN_WRITE: pin(s,emit,a,b); return 1;
    case PC_AUDIO_STREAM: stream_control(s,emit,a,b); return 1;
    case PC_AUDIO_STREAM_MAP: {
        static const uint8_t op[]={0,1,5,8,9,10,6};
        if((a&255)<sizeof op) stream_control(s,emit,op[a&255],b);
        return 1;
    }
    default: return 0;
    }
    s->levels[index]=a; s->levels[index+1]=b;
    return 1;
}

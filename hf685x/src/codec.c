/* PCM entry points. Context offsets are bytes, samples and parameters
 * occupy halfwords. The deeper analysis and synthesis calls use their
 * original addresses until each has its own checked replacement. */
#include "fixed.h"
#include "vocoder.h"

typedef uint8_t Context;
#define AT(p,n) ((uint16_t *)((p)+(n)))
#define FIELD(p,n) (*AT(p,n))
enum { HISTORY=5028, WINDOW=24, CURRENT=2360, PARAMS=1004, QUANTUM=80 };
extern void codec_condition(void *,uint16_t *,const uint16_t *,int);
extern int codec_spectrum(uint16_t *,uint16_t *,const void *,int,int,int,uint16_t *,int,int);
extern void codec_measure(Context *,uint16_t *,int,uint16_t *,int,Context *,int,int16_t *,Context *);
extern void codec_features(uint16_t *,int,uint16_t *,uint16_t *,int,Context *,int);
extern void codec_track(Context *,uint16_t *,int,int,int,int);
extern int codec_adjust(Context *,Context *,Context *);
extern int codec_pack(uint16_t *,unsigned,int,int,Context *,int);
extern int codec_unpack(const uint16_t *,unsigned,int,int,Context *,uint16_t *,Context *);
extern void codec_synthesize(const void *,int16_t *,int,int,Context *);
extern void *codec_control(void *,int,int);
extern int codec_get(void *);
extern int codec_class(int);
extern void codec_set(void *,int,int);
extern int codec_parameters(void *,void *,void *,int);
extern void codec_state_init(void *);
extern int codec_configure(int,void *,void *);

static inline __attribute__((always_inline)) int block_size(int n)
{
    return n<76 ? 76 : n>84 ? 84 : n;
}

void codec_analyze(Context *s,const uint16_t *samples,int n,int flags,int phase)
{
    uint16_t scratch[258];
    int16_t scale=0;
    uint16_t *history=AT(s,HISTORY), *window=AT(s,WINDOW);
    copy_samples(history,history+n,383-n);
    if (flags&256) copy_samples(history+383-n,samples,n);
    else codec_condition(s,history+383-n,samples,n);
    copy_samples(AT(s,1056),AT(s,540),258);
    FIELD(s,1576)=FIELD(s,1574);
    copy_samples(AT(s,540),window,258);
    FIELD(s,1574)=FIELD(s,1572);
    const void *table=*(const void *volatile *)0x411520;
    FIELD(s,1572)=codec_spectrum(window,AT(s,5084),table,-7,199,0,scratch,8,1);
    codec_measure(s+2896,window,phase,history,n,s+CURRENT,flags&128,&scale,s+5816);
    codec_features(window,phase,history,scratch,n,s+CURRENT,scale);
    codec_track(s+4976,window,(int16_t)FIELD(s,1572),flags,phase,(int16_t)FIELD(s,2744));
}

int codec_encode(uint16_t *bits,unsigned argument,const uint16_t *samples,int count,
                 int16_t flags,int16_t phase,int16_t gain,Context *s)
{
    codec_analyze(s,samples,block_size(count),flags,phase);
    if (!(phase&1)) return 0;
    int adjust=0;
    if (flags&0x2000) {
        int x=codec_adjust(s+CURRENT,s+1594,s+5794);
        adjust=(int16_t)((87084u*x)>>16);
    }
    return (int16_t)codec_pack(bits,argument,flags,gain,s,adjust);
}

void *encoder_control(Context *s,int arg) { return codec_control(s+5002,arg,0); }
int encoder_mode(Context *s) {
    s+=4992;
    __asm__("" : "+r"(s)); /* Keep the load within the 12-byte entry. */
    return (int16_t)FIELD(s,10);
}

void codec_report(Context *s,const VoiceBlock *v)
{
    copy_samples(AT(s,1560),(const uint16_t *)v,26);
}

int codec_decode(int16_t *pcm,int count,const uint16_t *bits,unsigned argument,
                 int16_t flags,int16_t phase,Context *s)
{
    int n=block_size(count);
    FIELD(s,372)=QUANTUM;
    if (phase) {
        codec_synthesize(s+PARAMS,pcm,n,phase,s);
        return 0;
    }
    uint16_t scratch[68];
    fill_samples(scratch,0,68);
    int result=codec_unpack(bits,argument,flags,n,s+PARAMS,scratch,s);
    codec_synthesize(scratch,pcm,n,phase,s);
    return (int16_t)result;
}

void *decoder_control(Context *s,int arg) { return codec_control(s+1956,arg,0); }
int decoder_mode(Context *s) { return (int16_t)FIELD(s,1956); }
int decoder_get(Context *s) { return (int16_t)codec_get(s+1956); }

int decoder_set(Context *s,int mode,int value)
{
    if (codec_class(mode)==4) mode=32;
    FIELD(s,1952)=mode;
    codec_set(s+1954,mode,value);
    return 16384;
}

int decoder_parameters(uint16_t *out,Context *s)
{
    return (int16_t)codec_parameters(out,out+1,s+1140,1);
}

int decoder_size(void) { return 1014; }

int decoder_init(Context *s,int profile)
{
    fill_samples(AT(s,0),0,1014);
    FIELD(s,1990)=-30;
    FIELD(s,1986)=0x1c94;
    decoder_set(s,32,-10);
    codec_state_init(s+1140);
    codec_state_init(s+1276);
    uint16_t seed=FIELD(s,1612);
    for (int offset=1614; offset<=1780; offset+=2) {
        seed=173*seed+13849;
        FIELD(s,offset)=seed;
    }
    FIELD(s,1612)=seed;
    return codec_configure(profile,s+1956,s+1412);
}

extern int codec_convert(uint16_t *,int,int);
extern void codec_filter_init(Context *,int,int,int);

int encoder_set(Context *s,int mode,int value)
{
    if (codec_class(mode)==4) mode=32;
    FIELD(s,4980)=mode;
    codec_set(s+4978,mode,value);
    return 16384;
}

int encoder_get(Context *s) { return (int16_t)codec_get(s+5002); }

int encoder_parameters(uint16_t *out,Context *s)
{
    if (FIELD(s,4976)) {
        out[0]=FIELD(s,4980);
        out[1]=FIELD(s,4978);
    } else {
        out[0]=255;
        out[1]=0xb001;
        const int16_t *codes=(const int16_t *)(s+4986);
        const int16_t *pair=codes+2;
        const int16_t *end=pair+4;
        for (; pair!=end; pair+=2) {
            int code=*codes++;
            if (code==255) continue;
            int a=pair[0];
            int b=pair[1];
            out[0]=code;
            out[1]=code>127 ? (a+b)>>1 : b;
        }
    }
    return (int16_t)codec_convert(out+1,(int16_t)out[0],(int16_t)out[1]);
}

void encoder_level(Context *s,int level) { FIELD(s,2438)=level; }
int encoder_size(void) { return 2928; }

int encoder_init(Context *s,int profile,int reset)
{
    if (reset) {
        fill_samples(AT(s,0),0,2928);
        fill_samples(AT(s,4464),-15,7);
        FIELD(s,1584)=0x2aab;
        FIELD(s,1586)=FIELD(s,1588)=0x147b;
        fill_samples(AT(s,1594),4096,5);
        fill_samples(AT(s,1604),32767,5);
        fill_samples(AT(s,1614),3,40);
        fill_samples(AT(s,1694),1,40);
        fill_samples(AT(s,1774),-30,5);
        fill_samples(AT(s,1802),-30,3);
        fill_samples(AT(s,1808),32767,24);

        FIELD(s,2424)=0xa000;
        FIELD(s,2426)=15;
        FIELD(s,2432)=0xe201;
        FIELD(s,2438)=300;
        FIELD(s,2440)=0xd301;
        for (int i=0;i<6;i++) FIELD(s,2442+2*i)=0xa401-1024*i;
        fill_samples(AT(s,2454),0x8c01,10);
        fill_samples(AT(s,2474),5,16);
        fill_samples(AT(s,2506),32767,16);
        fill_samples(AT(s,2538),5,16);
        fill_samples(AT(s,2570),300,16);
        FIELD(s,2674)=0xe200;
        FIELD(s,2676)=20000;
        FIELD(s,2678)=-16;
        fill_samples(AT(s,2712),-30,16);
        FIELD(s,4654)=8192;
        encoder_set(s,32,-10);
        FIELD(s,4976)=0;
        fill_samples(AT(s,4990),0xb001,6);
        codec_filter_init(s,-22,20,-10);
    }
    return codec_configure(profile,s+5002,s+2748);
}

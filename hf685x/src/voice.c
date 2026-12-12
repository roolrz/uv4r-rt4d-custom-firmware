/* Channel coding for 72-element voice blocks. Each bit occupies a halfword.
 * This layer receives codec parameters already converted into bits. */
#include <stdint.h>
#include <stddef.h>
#include "fixed.h"

#include "voice.h"
#include "voice_tables.h"

#ifdef NATIVE_VOICE
#define FIT_INTERLEAVE
static int sat_add(int a,int b)
{
    int64_t sum=(int64_t)a+b;
    return sum>INT32_MAX ? INT32_MAX : sum<INT32_MIN ? INT32_MIN : (int)sum;
}
#else
#define FIT_INTERLEAVE __attribute__((optimize("O2")))
#define sat_add __builtin_arm_qadd
#endif

unsigned bits_pack(const int16_t *p, unsigned n)
{
    unsigned value = 0;
    while (n--) value = (value << 1) | (unsigned)*p++;
    return value;
}

uint16_t *bits_unpack(int32_t value, uint16_t *p, unsigned n)
{
    uint16_t *end = p+n;
    while (n) {
        p[--n] = value & 1;
        value >>= 1;
    }
    return end;
}

int voice_layout(VoiceBlock *v,int enable)
{
    if (enable) {
        v->enabled = 1;
        v->groups[0] = v->groups[1] = 1;
        v->groups[2] = v->groups[3] = 0;
        v->payload = 49;
    }
    v->parity = 12*v->groups[0] + 11*v->groups[1] + 5*v->groups[2] + 4*v->groups[3];
    v->total = v->payload + v->parity;
    return v->parity;
}

int voice_init(VoiceBlock *v, int enable)
{
    fill_samples((uint16_t *)v,0,34);
    return voice_layout(v,enable);
}

unsigned append_parity(unsigned value, unsigned n)
{
    const uint16_t *masks = voice_parity_masks;
    const uint8_t *weight = byte_weight;
    unsigned result = value;
    do {
        uint16_t selected = (value & *masks++) << 4;
        unsigned parity = weight[selected&255] + weight[selected>>8];
        result = (result<<1) | (parity&1);
    } while (--n);
    return result;
}

/* O2 fits the two original 56-byte entry slots. */
FIT_INTERLEAVE
uint16_t *voice_interleave(uint16_t *dst,const uint16_t *src)
{
    for (unsigned i=0; i<72; i++)
        dst[i] = src[(i>>2) + 18*(i&3)];
    return dst+72;
}

FIT_INTERLEAVE
uint16_t *voice_deinterleave(uint16_t *dst,const uint16_t *src)
{
    for (unsigned i=0; i<72; i++)
        dst[(i>>2) + 18*(i&3)] = src[i];
    return dst+18;
}

uint16_t *voice_whiten(uint16_t *p,unsigned n,unsigned seed,int level)
{
    uint16_t state = seed<<4;
    do {
        state = 173*state + 13849;
        if (state & 0x8000) *p = level - *p;
        p++;
    } while (--n);
    return p;
}

/* Modes 0..6 select 49,48,47,46,45,45,45 payload bits. Missing
 * positions are explicitly cleared using a one-based puncture list. */
int voice_encode(uint16_t *out,const uint16_t *bits,unsigned mode,VoiceBlock *v)
{
    if (v->enabled) {
        uint16_t work[72];
        v->payload = voice_payload_bits[mode];
        unsigned first = bits_pack((const int16_t *)bits,12);
        unsigned second = bits_pack((const int16_t *)bits+12,12);
        bits_unpack(append_parity(first,12),work,24);
        bits_unpack(append_parity(second,11),work+24,23);
        voice_whiten(work+24,23,first,1);
        copy_samples(work+47,bits+24,v->payload-24);
        const int16_t *positions = voice_puncture_positions;
        for (unsigned i=0; i<mode; i++) work[positions[i]] = 0;
        voice_interleave(out,work);
    }
    return v->total;
}

enum { WORD_MASK = 0x7fffff, SYNDROME_MASK = 0x7ff, FEEDBACK = 0x475 };

/* The low eleven bits form the remainder. The two fallback masks
 * also carry the corresponding data-bit correction in their upper half. */
int voice_correct_rotation(unsigned *word, unsigned *remainder, int limit, unsigned mask)
{
    const uint8_t *weight = byte_weight;
    unsigned syndrome = *remainder;
    for (unsigned rotation=0; rotation<23; rotation++) {
        syndrome &= SYNDROME_MASK;
        unsigned diff = syndrome ^ mask;
        unsigned low = diff & SYNDROME_MASK;
        if (weight[low&255] + weight[low>>8] <= limit) {
            *word = (*word ^ (diff>>rotation) ^ (diff<<(23-rotation))) & WORD_MASK;
            *remainder = diff;
            return 1;
        }
        syndrome <<= 1;
        if (syndrome & 0x800) syndrome ^= FEEDBACK;
    }
    *remainder = syndrome;
    *word &= WORD_MASK;
    return 0;
}

unsigned voice_correct(unsigned word)
{
    unsigned syndrome = 0;
    for (unsigned bit=0x400000; bit; bit>>=1) {
        syndrome = (syndrome<<1) | !!(word & bit);
        if (syndrome & 0x800) syndrome ^= FEEDBACK;
    }
    if (!voice_correct_rotation(&word,&syndrome,3,0) &&
        !voice_correct_rotation(&word,&syndrome,2,0x10366))
        voice_correct_rotation(&word,&syndrome,2,0x206cc);
    return word;
}

unsigned voice_distance(int bits,const int16_t *samples,int count,unsigned width)
{
    unsigned sum=0;
    int level=(1u<<width)-1;
    while (count>0) {
        unsigned error = samples[--count] - (bits&1 ? level : 0);
        sum += error*error;
        bits >>= 1;
    }
    return sum;
}

/* Rank the least reliable soft bits first. Equal scores keep the order
 * of the original scan from the low end of the packed word. */
void voice_weak_bits(unsigned *out,const int16_t *samples,int count,int keep,unsigned width)
{
    int16_t score[16];
    unsigned level=1u<<width;
    for (int i=0; i<keep; i++) {
        score[i]=level;
        out[i]=0;
    }
    for (int i=0; i<count; i++) {
        int distance=2*samples[count-1-i]+1-(int)level;
        if (distance<0) distance=-distance;
        int j=0;
        while (j<keep && score[j]<=distance) j++;
        if (j==keep) continue;
        for (int k=keep-1; k>j; k--) {
            score[k]=score[k-1];
            out[k]=out[k-1];
        }
        score[j]=distance;
        out[j]=1u<<i;
    }
}

static unsigned hard_bits(const int16_t *samples,int count,unsigned width)
{
    unsigned bits=0;
    for (int i=0; i<count; i++)
        bits=(bits<<1) | (unsigned)(samples[i]>>(width-1));
    return bits;
}

void voice_combinations(unsigned *out,const int16_t *samples,int count,unsigned width,int trials)
{
    unsigned masks[4];
    voice_weak_bits(masks,samples,count,4,width);
    out[0]=hard_bits(samples,count,width);
    for (int i=1; i<trials; i++) {
        unsigned word=out[0];
        for (int j=0; j<4; j++)
            if (i & (1<<j)) word^=masks[j];
        out[i]=word;
    }
}

void voice_single_flips(unsigned *out,const int16_t *samples,int count,unsigned width,int trials)
{
    unsigned masks[4];
    voice_weak_bits(masks,samples,count,4,width);
    out[0]=hard_bits(samples,count,width);
    for (int i=1; i<trials; i++) out[i]=out[0]^masks[i-1];
}

typedef void (*MakeCandidates)(unsigned *,const int16_t *,int,unsigned,int);
typedef unsigned (*CorrectWord)(unsigned);

static unsigned weight32(unsigned word)
{
    const uint8_t *weight = byte_weight;
    return weight[word&255] + weight[(word>>8)&255] +
           weight[(word>>16)&255] + weight[word>>24];
}

unsigned voice_best(int32_t *distance,unsigned *words,int trials,const int16_t *samples,
                    int count,unsigned width,MakeCandidates candidates,CorrectWord correct,
                    int extended)
{
    candidates(words,samples,count,width,trials);
    int32_t best=INT32_MAX;
    unsigned result=0;
    for (int i=0; i<trials; i++) {
        unsigned word=correct(words[i]>>extended);
        if (extended)
            word=(word<<1) | (weight32(word<<(33-count))&1);
        int32_t cost=voice_distance(word,samples,count,width);
        if (cost<best) { best=cost; result=word; }
        if (!i && (width<=1 || words[0]==word)) break;
    }
    *distance=best;
    return result;
}


static int blend_error(int previous, int ratio)
{
    int term=((int16_t)ratio*0x6666)>>1;
    int value=sat_add(term,previous*0x799a*2);
    return sat_add(value,32768)>>16;
}

int smooth_errors(int previous,int errors,int length)
{
    int ratio=voice_divide((int32_t)((uint32_t)errors<<16),length);
    return blend_error(previous,ratio);
}

int voice_reference(uint16_t *out,int decoded,int enabled)
{
    if (!enabled) return 0;
    const int16_t *pattern=decoded ? voice_fallback : voice_sync;
    int n=decoded ? 49 : 72;
    for (int i=0; i<n/16; i++)
        out=bits_unpack(pattern[i],out,16);
    bits_unpack(pattern[n/16],out,n%16);
    return n;
}

static int headroom(int x)
{
    if (!x) return 0;
    unsigned mag=x<0 ? ~x : x;
    return mag ? __builtin_clz(mag)-1 : 31;
}

static int shift_by(int value,int places)
{
    if (places<0) return value>>(-places>31 ? 31 : -places);
    return places>=32 ? 0 : (int)((unsigned)value<<places);
}

static void normalize_soft(int16_t *soft,int count,int level)
{
    unsigned energy=0;
    for (int i=0; i<count; i++) {
        int d=(int16_t)(2*soft[i]-level);
        energy+=d*d;
    }
    int target=count*127*127;
    int a=headroom(target), b=headroom(energy), exp;
    int divisor=sat_add(32768,(int)(energy<<b))>>16;
    int gain=fixed_ratio((unsigned)target<<a,31-a,divisor,31-b,&exp);
    gain=voice_root((unsigned)gain<<16,&exp);
    int shift=headroom(gain);
    gain=(int)((unsigned)gain<<shift)>>16;
    exp-=shift;
    int offset=0x400000u-(unsigned)shift_by(gain*level*2,exp-1);
    for (int i=0; i<count; i++) {
        int x=(int)((unsigned)offset+shift_by(2*gain*soft[i],exp))>>16;
        soft[i]=x<0 ? 0 : x>127 ? 127 : x;
    }
}

static void decode_groups(VoiceBlock *v,uint16_t *bits,int16_t *soft)
{
    int standard=v->enabled==1;
    int groups=standard ? 2 : 4;
    int trials=standard ? 16 : 8;
    for (int i=0; i<groups; i++) {
        unsigned words[16];
        int extended=standard && !i;
        int n=23+extended;
        unsigned code=voice_best(&v->distances[i],words,trials,soft,n,7,
                                 voice_combinations,voice_correct,extended);
        v->errors[i]=weight32((words[0]^code)<<(32-n));
        v->error_count+=v->errors[i];
        v->distance+=v->distances[i];
        unsigned payload=(code>>(11+extended))&4095;
        bits=bits_unpack(payload,bits,12);
        soft+=n;
        if (!i) voice_whiten((uint16_t *)soft,standard ? 23 : 114,payload,127);
    }
    for (int i=0; i<v->payload-12*groups; i++) bits[i]=soft[i]>>6;
}

int voice_decode(uint16_t *bits,int mode,const int16_t *in,int width,int flags,VoiceBlock *v)
{
    int16_t soft[144];
    uint16_t ref[144];
    for (int i=0; i<7; i++) v->distances[i]=v->errors[i]=0;
    v->distance=v->error_count=0;
    if (flags&12) {
        v->status=4;
        voice_reference(bits,1,v->enabled);
    } else {
        if (!v->enabled) mode=0;
        int n=voice_reference(ref,0,v->enabled);
        int level=(1<<width)-1;
        int energy=0, correlation=0;
        for (int i=0; i<n; i++) {
            int x=(int16_t)(2*in[i]-level);
            int product=x*(2*ref[i]-1);
            if (product<0) v->error_count++;
            energy+=x*x;
            correlation+=product;
        }
        int half=(int16_t)(correlation>>1);
        if (correlation>0 && (energy>>1)*(3*n/16)<half*half) {
            v->status=20;
            voice_reference(bits,1,v->enabled);
            v->error_average=smooth_errors(v->error_average,v->error_count,n);
        } else {
            /* Only the initialized 72-bit layout has defined sample data. */
            if (!v->enabled) return 0;
            v->payload=voice_payload_bits[mode];
            voice_deinterleave((uint16_t *)soft,(const uint16_t *)in);
            const int16_t *positions=voice_puncture_positions;
            for (int i=0; i<mode; i++) soft[positions[i]]=2*positions[i];
            normalize_soft(soft,v->total,level);
            if (mode>=5) soft[23]=64;
            if (mode==6) soft[46]=64;
            v->error_count=0;
            decode_groups(v,bits,soft);
            int standard=v->enabled==1;
            int threshold=standard ? 6 : 14;
            int cost=standard ? (mode ? 0x1fc90 : 0x1dc90) : 250000;
            v->error_average=smooth_errors(v->error_average,v->error_count,standard ? 47 : 137);
            int first=v->errors[0];
            v->status=0;
            if (width>1 || mode) {
                if (first>0 && v->error_count+first>threshold &&
                    v->distance+v->distances[0]>=cost) v->status=4;
            } else if (first>1 && (v->error_count>=threshold || first>3)) {
                v->status=4;
            }
        }
    }
    if (v->error_average>(width<=1 && !mode ? 0x3127 : 0x3958)) v->status|=8;
    return v->status;
}

/* Report data ends at byte 52. The receiving context retains its layout. */
int voice_report(VoiceBlock *dst,const VoiceBlock *src)
{
    copy_samples((uint16_t *)dst,(const uint16_t *)src,26);
    return 0;
}

int voice_enabled(const VoiceBlock *v)
{
    return v->enabled;
}

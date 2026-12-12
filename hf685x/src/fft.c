/* Block floating point complex FFT. Twiddles and permutation deltas come
 * from the original RAM table pointers. Values wrap at the ARM word size. */
#include <stdint.h>

typedef union { struct { int16_t re,im; }; uint32_t packed; } Complex;
typedef struct { int16_t re,im,unused,neg_im; } Rotation;

int fft_headroom(const Complex *v,int count)
{
    int peak=1<<24;
    do {
        int power;
        __asm__("smulbb %0,%1,%1\n\tsmlatt %0,%1,%1,%0"
                : "=&r"(power) : "r"(v++->packed) : "cc");
        if (power>peak) peak=power;
    } while (--count);
    return __builtin_clz((unsigned)peak)-2;
}

void fft_reorder(int16_t *v,int count)
{
    const int16_t *volatile *tables=(const int16_t *volatile *)0x4115e4;
    const int16_t *table=count==32 ? tables[0] : tables[1];
    int swaps=*table++;
    int16_t *a=v,*b=v;
    do {
        a+=*table++;
        b+=*table++;
        Complex tmp=*(Complex *)a;
        *(Complex *)a=*(Complex *)b;
        *(Complex *)b=tmp;
        a++;
        b++;
    } while (--swaps);
}

void fft_first(Complex *v,int count,int scale)
{
    int shift=scale==-2 ? 2 : scale==0 ? 0 : 1;
    for (int i=0;i<count;i+=2) {
        Complex a=v[i], b=v[i+1];
        v[i]=(Complex){{(a.re+b.re)>>shift,(a.im+b.im)>>shift}};
        v[i+1]=(Complex){{(a.re-b.re)>>shift,(a.im-b.im)>>shift}};
    }
}

void fft_stage(Complex *a,Complex *b,int step,int width,int groups,int scale)
{
    int shift=scale==-1 ? 16 : 15;
    for (int g=0;g<groups;g++,a+=2*width,b+=2*width) {
        const Rotation *table=*(const Rotation *volatile *)0x4115ec;
        for (int i=0;i<width;i++) {
            Rotation w=table[i*step];
            int x=b[i].re, y=b[i].im;
            uint32_t re=(uint32_t)(x*w.re)+y*w.neg_im;
            uint32_t im=(uint32_t)(y*w.re)+x*w.im;
            uint32_t u=(uint32_t)a[i].re<<15, v=(uint32_t)a[i].im<<15;
            a[i]=(Complex){{(int32_t)(u+re)>>shift,(int32_t)(v+im)>>shift}};
            b[i]=(Complex){{(int32_t)(u-re)>>shift,(int32_t)(v-im)>>shift}};
        }
    }
}

int fft_transform(Complex *v,int exponent,int order)
{
    int count=1<<order;
    const int32_t *scale_table=(const int32_t *)0x411504;
    int room=fft_headroom(v,count);
    int scale=(unsigned)(room+1)<=6 ? scale_table[room+1] : 0;
    fft_reorder((int16_t *)v,count);
    fft_first(v,count,scale);
    int step=128,width=2,groups=count/4;
    for (int i=1;i<order;i++) {
        room=(i&1) ? room-2 : fft_headroom(v,count);
        int adjust=room>1 ? 0 : -1;
        fft_stage(v,v+width,step,width,groups,adjust);
        scale+=adjust;
        step>>=1;
        groups>>=1;
        width*=2;
    }
    return exponent-scale;
}

int normalize_samples(int16_t *out,const int16_t *in,int count,int *exp)
{
    unsigned peak=0;
    const int16_t *p=in;
    int left=count;
    do {
        int x=*p++;
        unsigned mag=x<0 ? -x : x;
        if (mag>peak) peak=mag;
    } while (--left);
    unsigned shift=peak && peak<32768 ? __builtin_clz(peak)-17 : 0;
    do { *out++=(uint32_t)*in++<<shift; } while (--count);
    return *exp=(uint32_t)*exp-shift;
}

/* Called from 0x27b00 only after the caller's eight-byte comparison.
 * Keep the application's decision separate from the RAM writes. */
void dsp_table_init(void)
{
    volatile uint8_t *v=(volatile uint8_t *)0x411500;
    v[0]=0x88;
    v[1]=0x64;
    v[2]=0x78;
    v[3]=0x9b;
    v[4]=0xfe;
    for (int i=5;i<16;i++) v[i]=0xff;
    v[16]=0;
}

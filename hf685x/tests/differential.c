/* Freestanding harness, no physical devices. Compare against the reconstructed
 * image at its linked addresses under QEMU. */
#include "receive.h"
#include "fixed.h"
#include "vector.h"
#include "voice.h"

static void print(const char *s)
{
    while (*s)
        *(volatile uint32_t *)0x101f1000 = *s++;
}

static void hex(unsigned n)
{
    if (n > 15)
        hex(n >> 4);
    char d[] = {"0123456789abcdef"[n & 15], 0};
    print(d);
}

static void compare(const char *name, unsigned test, int expected, int actual)
{
    if (actual == expected)
        return;
    print("FAIL "); print(name); print(" case 0x"); hex(test);
    print(" expected 0x"); hex(expected); print(" got 0x"); hex(actual);
    print("\n");
    for (;;) {}
}

static unsigned random_word(void)
{
    static uint32_t seed = 0x12345678;
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static void check_uart(void)
{
    uint8_t buf[1024];
    for (unsigned i = 0; i < sizeof buf; i++)
        buf[i] = random_word();
    typedef uint16_t (*Checksum)(uint8_t *, uint16_t);
    for (unsigned n = 0; n <= sizeof buf; n++)
        compare("checksum", n, ((Checksum)0x33750)(buf, n), frame_checksum(buf, n));
    print("1025 checksum lengths OK\n");
}

static void check_sync(void)
{
    const uint64_t words[] = {0x7f7d5dd57dfdULL, 0x755fd7df75f7ULL,
                              0x5d577f7757ffULL, 0x7dffd5f55d5fULL};
    const unsigned modes[] = {1, 2, 4, 5};
    typedef int (*Detect)(int16_t *, unsigned, int16_t *);
    unsigned hits = 0;
    for (unsigned n = 0; n < 4096; n++) {
        int16_t samples[SYNC_SAMPLES];
        unsigned which = n % 4;
        int start = random_word() % 61;
        int sign = (n & 4) ? 1 : -1;
        int scale = (n & 8) ? 400 : 80;
        int noise = random_word() % (scale * 2);
        for (unsigned j = 0; j < SYNC_SAMPLES; j++)
            samples[j] = (int)(random_word() % (2*noise+1)) - noise;
        if (n % 7) {
            for (unsigned j = 0; j < 120; j++) {
                int level = (words[which] >> (47-2*(j/5))) & 1 ? -1 : 1;
                samples[start+j] += sign * level * scale;
            }
        }
        int16_t p = -1, q = -1;
        int expected = ((Detect)0x52ac8)(samples, modes[which], &p);
        int actual = detect_sync(samples, modes[which], &q);
        compare("phase", n, expected, actual);
        compare("polarity", n, p, q);
        hits += p != 0;
    }
    if (!hits || hits == 4096)
        print("FAIL sync coverage\n");
    print("4096 sync cases OK\n");
}

static void check_filter(void)
{
    static int16_t a[16+BLOCK], b[64+BLOCK], output[RING];
    RxState state = {a, b, output, 0};
    const int16_t *first = (const int16_t *)0x401044;
    const int16_t *second = (const int16_t *)0xd287c;
    const volatile int16_t *ring = (const volatile int16_t *)0x418ee8;
    typedef void (*Filter)(int16_t *);
    for (unsigned n = 0; n < 128; n++) {
        int16_t input[BLOCK];
        unsigned mode = (n / 2) % 5;
        *(volatile uint8_t *)0x4176c2 = mode;
        *(volatile uint8_t *)0x41765e = n & 1;
        for (unsigned j = 0; j < BLOCK; j++)
            input[j] = random_word() & (n < 64 ? 4095 : 65535);
        ((Filter)0x5079c)(input);
        filter_block(&state, input, mode, n & 1, first, second);
        compare("cursor", n, *(volatile uint16_t *)0x419fca, state.write);
        for (unsigned j = 0; j < RING; j++)
            compare("ring", n*RING+j, ring[j], state.ring[j]);
    }
    print("128 filter blocks, 30720 new samples OK\n");
}

static void check_audio(void)
{
    typedef int (*Mean)(int16_t *, int);
    typedef void (*Center)(int16_t *, int);
    int16_t raw[240], centered[240];
    for (int n = 1; n <= 240; n++) {
        int sum = 0;
        for (int i = 0; i < n; i++) {
            raw[i] = centered[i] = random_word();
            sum += raw[i];
        }
        int mean = sum/n;
        compare("mean", n, mean, ((Mean)0x3f698)(raw, n));
        ((Center)0x3f6d0)(centered, n);
        for (int i = 0; i < n; i++)
            compare("bias", n, (int16_t)(raw[i]-mean), centered[i]);
    }
    typedef void (*Reset)(void);
    typedef uintptr_t (*Take)(void);
    typedef void (*Release)(uintptr_t);
    ((Reset)0x3f710)();
    for (int i = 0; i < 8; i++)
        compare("pool", i, 0x411c3c+i*0xb42, ((Take)0x3f740)());
    compare("exhausted", 0, 0, ((Take)0x3f740)());
    ((Release)0x3f788)(0x411c3d);
    compare("foreign", 0, 0, ((Take)0x3f740)());
    for (int i = 7; i >= 0; i--)
        ((Release)0x3f788)(0x411c3c+i*0xb42);
    for (int i = 0; i < 8; i++)
        compare("reuse", i, 0x411c3c+i*0xb42, ((Take)0x3f740)());
    print("240 audio lengths and pool lifecycle OK\n");
}

static void initialize(void)
{
    for (unsigned i = 0x400020; i < 0x438838; i += 4)
        *(volatile uint32_t *)i = 0xa5a5a5a5;
    /* These boot helpers predate the normal ABI and clobber r4. */
    __asm__ volatile ("ldr r0, =0x101dc\n blx r0\n ldr r0, =0x101fc\n blx r0"
                      ::: "r0", "r1", "r2", "r3", "r4", "lr", "cc", "memory");
    for (unsigned i = 0x400020; i < 0x438838; i += 4) {
        uint32_t expected = i < 0x411bf0 ? *(volatile uint32_t *)(0x15bbf8+i-0x400020) : 0;
        compare("startup", i, expected, *(volatile uint32_t *)i);
    }
    print("data copy and BSS clear OK\n");
}

static void check_fixed(void)
{
    typedef int (*Binary)(int, int, int, int, int *);
    const Binary ref[] = {(Binary)0x15940, (Binary)0x159fc, (Binary)0x15ac4, (Binary)0x15b08};
    const Binary model[] = {fixed_add, fixed_reverse_sub, fixed_product, fixed_ratio};
    const int edges[] = {0,1,-1,32767,-32768,16384,-16384,2};
    typedef int (*Compare)(int, int, int, int);
    typedef unsigned (*Divide)(unsigned, unsigned);
    for (unsigned n = 0; n < 16384; n++) {
        int a = n < 1024 ? edges[n%8] : (int16_t)random_word();
        int b = n < 1024 ? edges[n/8%8] : (int16_t)random_word();
        int ea = (int)(random_word()%81)-40, eb = (int)(random_word()%81)-40;
        int x = n < 1024 ? (int32_t)((unsigned)a << 16) : (int)random_word();
        for (unsigned i = 0; i < 4; i++) {
            int e = 99, f = 99, arg = i == 3 ? x : a;
            int v = ref[i](arg,ea,b,eb,&e);
            int w = model[i](arg,ea,b,eb,&f);
            compare("mantissa", n*4+i, v, w);
            compare("exponent", n*4+i, e, f);
        }
        compare("greater",n,((Compare)0x15ba0)(a,ea,b,eb),fixed_greater(a,ea,b,eb));
        compare("less",n,((Compare)0x15c04)(a,ea,b,eb),fixed_less(a,ea,b,eb));
        typedef int (*Root)(int,int *);
        typedef int (*Ratio)(int,int);
        int re=ea, rf=ea;
        compare("root",n,((Root)0x15f3c)(x,&re),voice_root(x,&rf));
        compare("root exponent",n,re,rf);
        compare("divide signed",n,((Ratio)0x158ec)(x,b),divide_signed(x,b));
        compare("divide clamped",n,((Ratio)0x15890)(x,b),divide_clamped(x,b));
        compare("divide half",n,((Ratio)0x15840)(x,b),voice_divide(x,b));
        compare("divide",n,((Divide)0x16730)(x,b),quotient16(x,b));
    }
    print("16384 fixed-point vectors OK\n");
    int16_t table[514];
    int16_t *volatile *ptr = (int16_t *volatile *)0x411568;
    int16_t *saved = *ptr;
    *ptr = table;
    for (int i = 0; i < 514; i++) table[i] = random_word();
    typedef int (*Lookup)(int);
    for (int i = -32768; i <= 32767; i++) {
        unsigned j = i & 511;
        compare("lookup",j,((Lookup)0x15c68)(j),sample_lookup(j));
        compare("interp",i,((Lookup)0x15c88)(i),sample_interp(i));
        compare("offset",i,((Lookup)0x15cdc)(i),sample_offset(i));
    }
    *ptr = saved;
    print("65536 interpolation positions OK\n");
    uint16_t dst[80], expected[80], src[80];
    typedef uint16_t *(*Copy)(uint16_t *, const uint16_t *, int);
    typedef uint16_t *(*Fill)(uint16_t *, uint16_t, int);
    for (int n = -2; n <= 72; n++) {
        for (int k = 0; k < 8; k++) {
            for (int i = 0; i < 80; i++) {
                dst[i] = expected[i] = random_word();
                src[i] = random_word();
            }
            int off = 2+(k&1);
            const uint16_t *s = src+((k>>1)&1);
            uint16_t *e = k&4 ? ((Fill)0x16ff8)(expected+off,*s,n)
                              : ((Copy)0x16f54)(expected+off,s,n);
            uint16_t *d = k&4 ? fill_samples(dst+off,*s,n) : copy_samples(dst+off,s,n);
            compare("end pointer",n,e-expected,d-dst);
            for (int i = 0; i < 80; i++)
                compare("samples",n,expected[i],dst[i]);
        }
    }
    print("600 sample buffer cases OK\n");
}

static void check_vectors(void)
{
    _Alignas(4) int16_t x[130], y[130], a[66], b[66];
    int32_t wide[66];
    uint32_t p[66], q[66];
    typedef int (*Narrow)(const int16_t *, int);
    typedef int (*Wide)(const int32_t *, int);
    typedef int (*Sum)(const int32_t *, int, int *);
    typedef int (*Energy)(int *, const int16_t *, int);
    typedef uint32_t *(*Pair)(uint32_t *, const int16_t *, int);
    typedef int16_t *(*Op)(int16_t *,const int16_t *,const int16_t *,int);
    typedef int16_t *(*Scale)(int16_t *,const int16_t *,int,int,int,int);
    typedef int16_t *(*Shift)(int16_t *,const int16_t *,int,int);
    typedef int16_t *(*Right)(int16_t *,const int16_t *,int,unsigned);
    const Op stock[] = {(Op)0x1699c,(Op)0x169c4,(Op)0x169f8,(Op)0x16a20};
    const Op model[] = {add16,add_sat16,sub16,sub_sat16};
    for (int k = 0; k < 2048; k++) {
        int n = k%64+1;
        for (int i = 0; i < 130; i++) {
            x[i] = k < 64 ? 0 : k < 128 ? -32768 : k < 192 ? 32767 : (int16_t)random_word();
            y[i] = (int16_t)random_word();
            if (i < 66) {
                wide[i] = k < 64 ? 0 : k < 128 ? INT32_MIN : (int32_t)random_word();
                a[i] = b[i] = 123;
                p[i] = q[i] = 456;
            }
        }
        int e = -3, f = -3;
        compare("sum16",k,((Narrow)0x168b0)(x,n),sum16(x,n));
        compare("mean16",k,((Narrow)0x167d0)(x,n),mean16(x,n));
        compare("max16",k,((Narrow)0x167f8)(x,n),max16(x,n));
        compare("max32",k,((Wide)0x1685c)(wide,n),max32(wide,n));
        compare("argmax16",k,((Narrow)0x16824)(x,n),argmax16(x,n));
        compare("argmax32",k,((Wide)0x1687c)(wide,n),argmax32(wide,n));
        compare("headroom",k,((Narrow)0x16c88)(x,n),headroom16(x,n));
        compare("sum32",k,((Sum)0x168d0)(wide,n,&e),sum32(wide,n,&f));
        compare("sum exponent",k,e,f);
        compare("energy",k,((Energy)0x16ad4)(&e,x,n),energy16(&f,x,n));
        compare("energy exponent",k,e,f);
        compare("pair end",k,((Pair)0x16ba4)(p,x,n)-p,pair_energy(q,x,n)-q);
        for (int i = 0; i < 66; i++) compare("pair energy",k,p[i],q[i]);
        for (int j = 0; j < 8; j++) {
            int16_t *u, *v;
            int shift = k%79-39;
            if (j < 4) {
                u = stock[j](a,x,y,n);
                v = model[j](b,x,y,n);
            } else if (j == 4) {
                u = ((Scale)0x16a54)(a,x,n,y[0],shift,1);
                v = scale16(b,x,n,y[0],shift,1);
            } else if (j == 5) {
                u = ((Shift)0x16ab0)(a,x,n,y[0]);
                v = gain16(b,x,n,y[0]);
            } else if (j == 6) {
                u = ((Shift)0x16bcc)(a,x,n,shift);
                v = shift16(b,x,n,shift);
            } else {
                u = ((Right)0x16c3c)(a,x,n,k%40);
                v = right16(b,x,n,k%40);
            }
            compare("vector end",k*8+j,u-a,v-b);
            for (int i = 0; i < 66; i++) compare("vector samples",k*8+j,a[i],b[i]);
        }
    }
    print("2048 DSP vectors, 18 operations OK\n");
}

static void check_voice(void)
{
    typedef unsigned (*Pack)(const uint16_t *,unsigned);
    typedef uint16_t *(*Unpack)(int32_t,uint16_t *,unsigned);
    typedef unsigned (*Parity)(unsigned,unsigned);
    typedef int (*Init)(int16_t *,int);
    typedef int (*Encode)(uint16_t *,const uint16_t *,unsigned,int16_t *);
    typedef uint16_t *(*Permute)(uint16_t *,const uint16_t *);
    typedef uint16_t *(*Whiten)(uint16_t *,unsigned,unsigned,int);
    const uint16_t *masks = (const uint16_t *)0xd1714;
    int16_t layout[34];
    uint16_t input[72], output[72], tmp[72], result[72];
    compare("voice disabled",0,((Init)0x26cc8)(layout,0),0);
    compare("voice bypass",0,((Encode)0x26cf0)(output,input,0,layout),0);
    compare("voice enabled",0,((Init)0x26cc8)(layout,1),23);
    compare("voice layout",0,layout[26],72);
    compare("voice payload",0,layout[27],49);
    compare("voice enabled flag",0,layout[33],1);
    for (unsigned value=0; value<4096; value++) {
        compare("unpack",value,((Unpack)0x25614)(value,input,12)-input,12);
        compare("pack",value,((Pack)0x255e4)(input,12),value);
        unsigned expected=value;
        for (unsigned j=0; j<12; j++) {
            unsigned bit=0;
            for (unsigned x=value&masks[j]; x; x>>=1) bit^=x&1;
            expected = (expected<<1)|bit;
            if (j>=10) compare("parity",value,((Parity)0x26f88)(value,j+1),expected);
        }
    }
    print("4096 payload values, both parity lengths OK\n");
    typedef unsigned (*Correct)(unsigned);
    typedef unsigned (*Distance)(int,const int16_t *,int,unsigned);
    Correct correct=(Correct)0x26ebc;
    unsigned patterns=0;
    for (unsigned v=0; v<8; v++) {
        unsigned code=((Parity)0x26f88)(v*585,11);
        compare("clean",v,code,correct(code));
        patterns++;
        for (unsigned i=1; i<0x800000; i<<=1) {
            compare("one bit",i,code,correct(code^i));
            patterns++;
            for (unsigned j=i<<1; j<0x800000; j<<=1) {
                compare("two bits",i|j,code,correct(code^i^j));
                patterns++;
                for (unsigned b=j<<1; b<0x800000; b<<=1) {
                    compare("three bits",i|j|b,code,correct(code^i^j^b));
                    patterns++;
                }
            }
        }
    }
    compare("pattern count",0,16384,patterns);
    for (unsigned k=0; k<1024; k++) {
        unsigned n=k%25, bits=random_word(), width=1+k%8, sum=0;
        int16_t soft[24];
        for (unsigned i=0; i<n; i++) {
            soft[i] = random_word() & 255;
            int d = soft[i] - ((bits>>(n-1-i))&1 ? (1<<width)-1 : 0);
            sum += d*d;
        }
        compare("soft distance",k,sum,((Distance)0x27334)(bits,soft,n,width));
    }
    print("16384 correction patterns, 1024 soft distances OK\n");
    typedef void (*Select)(unsigned *,const int16_t *,int,int,int);
    for (unsigned k=0; k<2048; k++) {
        int16_t samples[24];
        int width=1+k%8, level=1<<width, n=23+(k&1);
        unsigned hard=0, choices[16], singles[5], masks[4], chosen=0;
        for (int i=0; i<n; i++) {
            samples[i]=random_word() & (level-1);
            hard=(hard<<1)|(samples[i]>=level/2);
        }
        ((Select)0x271f8)(choices,samples,n,width,16);
        ((Select)0x272a8)(singles,samples,n,width,5);
        compare("hard",k,hard,singles[0]);
        for (int i=0; i<4; i++) {
            int best=level;
            masks[i]=0;
            for (int j=0; j<n; j++) {
                if (chosen & (1u<<j)) continue;
                int d=2*samples[n-1-j]+1-level;
                if (d<0) d=-d;
                if (d<best) { best=d; masks[i]=1u<<j; }
            }
            chosen|=masks[i];
            compare("single flip",k,hard^masks[i],singles[i+1]);
        }
        for (int i=0; i<16; i++) {
            unsigned candidate=hard;
            for (int j=0; j<4; j++) if (i & (1<<j)) candidate^=masks[j];
            compare("weak combinations",k,candidate,choices[i]);
        }
    }
    print("2048 soft candidate sets and tie ordering OK\n");
    for (unsigned i=0; i<72; i++) input[i]=i;
    compare("permute end",0,((Permute)0x26ff8)(tmp,input)-tmp,72);
    compare("inverse end",0,((Permute)0x27030)(result,tmp)-result,18);
    for (unsigned i=0; i<72; i++) compare("inverse",i,input[i],result[i]);
    for (unsigned k=0; k<4096; k++) {
        unsigned mode=k%7;
        unsigned length=((const uint8_t *)0xc148c)[mode];
        for (unsigned j=0; j<72; j++) {
            input[j]=random_word()&1;
            tmp[j]=0;
        }
        for (unsigned r=0; r<2; r++) {
            unsigned base=r*24;
            for (unsigned j=0; j<12; j++) tmp[base+j]=input[12*r+j];
            for (unsigned j=0; j<12-r; j++)
                for (unsigned b=0; b<12; b++)
                    if (masks[j] & (2048>>b)) tmp[base+12+j]^=tmp[base+b];
        }
        unsigned first=0;
        for (unsigned i=0; i<12; i++) first=first*2+input[i];
        unsigned state=first<<4;
        for (unsigned j=24; j<47; j++) {
            state=(state*173+13849)&65535;
            tmp[j]^=state>>15;
        }
        for (unsigned j=24; j<length; j++) tmp[47+j-24]=input[j];
        for (unsigned j=0; j<mode; j++) tmp[((const uint16_t *)0xd172c)[j]]=0;
        compare("encode",k,((Encode)0x26cf0)(output,input,mode,layout),72);
        compare("payload",k,layout[27],length);
        for (unsigned j=0; j<72; j++)
            compare("interleave",k*72+j,output[j],tmp[(j%4)*18+j/4]);
        ((Whiten)0x27388)(tmp,72,first,127);
        ((Whiten)0x27388)(tmp,72,first,127);
        for (unsigned j=0; j<72; j++)
            compare("restore",k*72+j,output[j],tmp[(j%4)*18+j/4]);
    }
    print("4096 voice blocks, seven modes and whitening round trips OK\n");
}

static void check_decode(void)
{
    typedef int (*Decode)(uint16_t *,int,const int16_t *,int,int,VoiceBlock *);
    typedef int (*Init)(VoiceBlock *,int);
    typedef int (*Encode)(uint16_t *,const uint16_t *,unsigned,VoiceBlock *);
    typedef int (*Ref)(uint16_t *,int,int);
    VoiceBlock a, b, tx;
    ((Init)0x26cc8)(&tx,1);
    ((Init)0x26cc8)(&a,1);
    ((Init)0x26cc8)(&b,1);
    unsigned clean=0;
    for (unsigned k=0; k<4096; k++) {
        unsigned mode=k%7, width=(k%2 ? 7 : 1);
        unsigned level=(1u<<width)-1, flags=(k%53==1 ? 4 : 0);
        uint16_t input[72], wire[72], original[72], model[72];
        int16_t soft[72];
        for (int i=0; i<72; i++) {
            input[i]=random_word()&1;
            original[i]=model[i]=0x5555;
        }
        ((Encode)0x26cf0)(wire,input,mode,&tx);
        if (k%53==2) ((Ref)0x262cc)(wire,0,1);
        for (int i=0; i<72; i++) {
            soft[i]=wire[i]*level;
            if (k%4>=2 && k%53!=2) soft[i]=random_word()&level;
        }
        int expected=((Decode)0x26370)(original,mode,soft,width,flags,&a);
        int observed=voice_decode(model,mode,soft,width,flags,&b);
        compare("decoder status",k,expected,observed);
        for (unsigned i=0; i<72; i++)
            compare("decoded bit",k*128+i,original[i],model[i]);
        for (unsigned i=0; i<sizeof a; i++)
            compare("decoder state",k*128+i,((uint8_t *)&a)[i],((uint8_t *)&b)[i]);
        if (!(k%4>=2 || flags || k%53==2 || mode || (expected&20))) {
            for (int i=0; i<49; i++) compare("clean voice",k*128+i,input[i],original[i]);
            clean++;
        }
    }
    compare("clean blocks",0,1,clean>200);
    typedef int (*Report)(VoiceBlock *,const VoiceBlock *);
    typedef int (*Enabled)(const VoiceBlock *);
    VoiceBlock snapshot;
    ((Init)0x26cc8)(&snapshot,0);
    compare("report",0,0,((Report)0x26b44)(&snapshot,&a));
    for (int i=0; i<52; i++)
        compare("metrics",i,((uint8_t *)&a)[i],((uint8_t *)&snapshot)[i]);
    compare("layout retained",0,0,((Enabled)0x26c10)(&snapshot));
    compare("layout enabled",0,1,((Enabled)0x26c10)(&a));
    print("4096 voice decodes, status and all 68 state bytes OK\n");
}

void test(void)
{
    initialize();
    check_uart();
    check_sync();
    check_filter();
    check_audio();
    check_fixed();
    check_vectors();
    check_voice();
    check_decode();
    print("done\n");
    for (;;) {}
}

__asm__(".global _start\n_start:\n ldr sp, =0x600000\n b test\n");

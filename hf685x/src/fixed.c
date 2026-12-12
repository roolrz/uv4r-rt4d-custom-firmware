/* Signed fixed-point operations with separate exponent and 16-bit mantissa.
 * Preserve ARM arithmetic right shifts and modulo-32-bit intermediates. */
#include "fixed.h"
#include "voice_tables.h"
#include <limits.h>

static int normalize(uint32_t bits, int exp, int *out)
{
    uint32_t mag = (int32_t)bits < 0 ? ~bits : bits;
    unsigned shift = !bits ? 0 : mag ? __builtin_clz(mag)-1 : 31;
    int mantissa = (int32_t)(bits << shift) >> 16;
    *out = mantissa ? exp - (int)shift : 0;
    return mantissa;
}

static int32_t align_mantissa(int x, unsigned places)
{
    return (int32_t)((uint32_t)x << 16) >> (places < 32 ? places : 31);
}

static inline __attribute__((always_inline)) int combine(int a, int ea, int b, int eb, int *exp, int subtract)
{
    if (!a || eb-ea > 31) {
        *exp = b ? eb : 0;
        return b;
    }
    if (!b || ea-eb > 31) {
        *exp = ea;
        return !subtract ? a : a == INT16_MIN ? INT16_MAX : -a;
    }
    int common = (ea > eb ? ea : eb) + 1;
    uint32_t x = align_mantissa(a, common-ea);
    uint32_t y = align_mantissa(b, common-eb);
    return normalize(subtract ? y-x : y+x, common, exp);
}

int fixed_add(int a, int ea, int b, int eb, int *out)
{
    return combine(a,ea,b,eb,out,0);
}

int fixed_reverse_sub(int a, int ea, int b, int eb, int *out)
{
    return combine(a,ea,b,eb,out,1);
}

int fixed_product(int a, int ea, int b, int eb, int *out)
{
    return normalize((uint32_t)a * b * 2u, ea + eb, out);
}

/* The restoring divider propagates the old carry into the next iteration. */
unsigned quotient16(uint32_t dividend, uint32_t divisor)
{
    uint32_t delta = 0u - (divisor << 15);
    uint32_t carry = 0;
    for (unsigned i = 0; i < 16; i++) {
        uint32_t x = i ? dividend << 1 : dividend;
        uint32_t sum = x + delta + carry;
        carry = sum < x || (sum == x && carry);
        dividend = carry ? sum : sum - delta;
    }
    return (dividend * 2 + carry) & 65535;
}

int fixed_ratio(int a, int ea, int b, int eb, int *out)
{
    int negative = (a ^ b) < 0;
    if (a < 0)
        a = a == INT32_MIN ? INT32_MAX : -a;
    if (b < 0)
        b = b == INT16_MIN ? INT16_MAX : -b;
    if (a >= (int32_t)((uint32_t)b << 16)) {
        a >>= 1;
        ea++;
    }
    unsigned q = quotient16(a, b) >> 1;
    return normalize((negative ? 0u-q : q) << 16, ea-eb, out);
}

int fixed_greater(int a, int ea, int b, int eb)
{
    a = (int16_t)a;
    b = (int16_t)b;
    if (!a) ea = eb;
    if (!b) eb = ea;
    int common = ea > eb ? ea : eb;
    return align_mantissa(a, common-ea) > align_mantissa(b, common-eb);
}

int fixed_less(int a, int ea, int b, int eb)
{
    return fixed_greater(b, eb, a, ea);
}

#define TABLE voice_wave
int sample_lookup(unsigned index) { return TABLE[index]; }

static int interpolate(int position, unsigned mask)
{
    unsigned x = position < 0 ? -position : position;
    const int16_t *table = TABLE;
    unsigned i = (x >> 16) & mask;
    uint32_t frac = (uint16_t)x;
    uint32_t y = (uint32_t)table[i] << 16;
    y += frac * (table[i+1] - table[i]);
    return (int32_t)y >> 16;
}

int sample_interp(int x) { return interpolate((int16_t)x * 1024, UINT32_MAX); }
int sample_offset(int x) { return interpolate((int16_t)x * 1024 + 0x1800000, 511); }

uint16_t *copy_samples(uint16_t *dst, const uint16_t *src, int count)
{
    while (count > 0) {
        *dst++ = *src++;
        count--;
    }
    return dst;
}

uint16_t *fill_samples(uint16_t *dst, uint16_t value, int count)
{
    while (count > 0) {
        *dst++ = value;
        count--;
    }
    return dst;
}

/* Three signed division variants use the same restoring divider. */
static int divide_magnitude(int a,int b,unsigned mode)
{
    int negative=(a^b)<0;
    if (a<0) a=a==INT32_MIN ? INT32_MAX : -a;
    if (b<0) b=b==INT16_MIN ? INT16_MAX : -b;
    int q=0;
    if (a>=b) {
        if (mode==1 && b<=(a>>16)) q=INT16_MAX;
        else q=quotient16(a,b)>>(mode!=2);
    }
    return negative ? -q : q;
}

int voice_divide(int a,int b) { return divide_magnitude(a,b,0); }
int divide_clamped(int a,int b) { return divide_magnitude(a,b,1); }
int divide_signed(int a,int b) { return divide_magnitude(a,b,2); }

int voice_root(int value,int *exp)
{
    if (!value) return 0;
    const int16_t *coef=voice_gain_curve;
    unsigned mag=value<0 ? ~value : value;
    unsigned shift=mag ? __builtin_clz(mag)-1 : 31;
    int e=*exp-(int)shift;
    int x=(int32_t)((unsigned)value<<shift)>>16;
    uint32_t y=2u*coef[0]*x + ((unsigned)coef[1]<<16) + 32768;
    y=2u*((int32_t)y>>16)*x + ((unsigned)coef[2]<<16) + 32768;
    y&=0xffff0000u;
    if (e&1) y=2u*((int32_t)y>>16)*coef[3];
    *exp=(e+1)>>1;
    return (y+32768)&0xffff0000u;
}

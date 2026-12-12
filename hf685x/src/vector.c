/* DSP vector primitives. All counts positive, as in the original loops.
 * Output buffers may alias an input at the same starting address. */
#include "vector.h"
#include "fixed.h"
#include <limits.h>

int sum16(const int16_t *x, int n)
{
    uint32_t sum = 0;
    do sum += *x++; while (--n);
    return sum;
}

int mean16(const int16_t *x, int n)
{
    int sum = sum16(x,n);
    unsigned mag = sum < 0 ? -(unsigned)sum : (unsigned)sum;
    unsigned q = quotient16(mag, n);
    return sum < 0 ? -(int)q : (int)q;
}

int max16(const int16_t *x, int n)
{
    int max = INT16_MIN;
    do {
        if (*x > max) max = *x;
        x++;
    } while (--n);
    return max;
}

int max32(const int32_t *x, int n)
{
    int max = INT32_MIN;
    do {
        if (*x > max) max = *x;
        x++;
    } while (--n);
    return max;
}

int argmax16(const int16_t *x, int n)
{
    int best = 0;
    for (int i = 1; i < n; i++)
        if (x[i] > x[best]) best = i;
    return best;
}

int argmax32(const int32_t *x, int n)
{
    int best = 0;
    for (int i = 1; i < n; i++)
        if (x[i] > x[best]) best = i;
    return best;
}

/* For vectors up to 32767 elements the magnitude fits in 46 bits. */
static int32_t normalized_sum(int64_t sum, int *exp)
{
    if (!sum) return 0;
    uint64_t mag = sum < 0 ? -sum : sum;
    unsigned hi = mag >> 32;
    if (hi || (mag & 0x80000000u)) {
        int shift = hi ? 33 - __builtin_clz(hi) : 1;
        *exp += shift;
        return sum >> shift;
    }
    int shift = __builtin_clz((unsigned)mag) - 1;
    *exp -= shift;
    return (uint32_t)sum << shift;
}

int32_t sum32(const int32_t *x, int n, int *exp)
{
    int64_t sum = 0;
    do sum += *x++; while (--n);
    return normalized_sum(sum, exp);
}

int32_t energy16(int *exp, const int16_t *x, int n)
{
    int64_t sum = 0;
    do {
        int v = *x++;
        sum += v*v;
    } while (--n);
    *exp = 0;
    return normalized_sum(sum*2, exp);
}

uint32_t *pair_energy(uint32_t *out, const int16_t *x, int n)
{
    do {
        int a = *x++, b = *x++;
        *out++ = 2u*((unsigned)(a*a) + (unsigned)(b*b));
    } while (--n);
    return out;
}

int16_t *add16(int16_t *out, const int16_t *x, const int16_t *y, int n)
{
    do *out++ = *x++ + *y++; while (--n);
    return out;
}

int16_t *sub16(int16_t *out, const int16_t *x, const int16_t *y, int n)
{
    do *out++ = *x++ - *y++; while (--n);
    return out;
}

int16_t *add_sat16(int16_t *out, const int16_t *x, const int16_t *y, int n)
{
    do {
        int a = *x++ * 65536, b = *y++ * 65536;
        *out++ = __builtin_arm_qadd(a,b) >> 16;
    } while (--n);
    return out;
}

int16_t *sub_sat16(int16_t *out, const int16_t *x, const int16_t *y, int n)
{
    do {
        int a = *x++ * 65536, b = *y++ * 65536;
        *out++ = __builtin_arm_qsub(a,b) >> 16;
    } while (--n);
    return out;
}

int16_t *scale16(int16_t *out, const int16_t *x, int n, int factor, int from, int to)
{
    int shift = from - to - 15;
    if (shift >= 0) {
        unsigned mul = shift >= 32 ? 0 : (unsigned)factor << shift;
        do *out++ = *x++ * mul; while (--n);
    } else {
        int right = shift <= -32 ? 31 : -shift;
        do *out++ = (*x++ * (int16_t)factor) >> right; while (--n);
    }
    return out;
}

int16_t *gain16(int16_t *out, const int16_t *x, int n, int factor)
{
    do *out++ = (*x++ * (int16_t)factor) >> 15; while (--n);
    return out;
}

int16_t *shift16(int16_t *out, const int16_t *x, int n, int shift)
{
    if (!shift && out != x)
        return (int16_t *)copy_samples((uint16_t *)out,(const uint16_t *)x,n);
    if (shift > 0) {
        unsigned mul = shift >= 16 ? 0 : 1u << shift;
        for (int i = 0; i < n; i++) out[i] = x[i] * mul;
    } else if (shift < 0) {
        int right = shift <= -32 ? 31 : -shift;
        for (int i = 0; i < n; i++) out[i] = x[i] >> right;
    }
    return out;
}

int16_t *right16(int16_t *out, const int16_t *x, int n, unsigned shift)
{
    return shift16(out,x,n,-(int)(shift > 31 ? 31 : shift));
}

int headroom16(const int16_t *x, int n)
{
    int peak = 0;
    do {
        int v = *x++;
        if (v < 0) v = -v;
        if (v > peak) peak = v;
    } while (--n);
    return !peak || peak >= 32768 ? 0 : 17 - __builtin_clz((unsigned)peak);
}

#pragma once
#include <stdint.h>

int fixed_add(int a, int ea, int b, int eb, int *out);
int fixed_reverse_sub(int a, int ea, int b, int eb, int *out);
int fixed_product(int a, int ea, int b, int eb, int *out);
unsigned quotient16(uint32_t dividend, uint32_t divisor);
int fixed_ratio(int a, int ea, int b, int eb, int *out);
int fixed_greater(int a, int ea, int b, int eb);
int fixed_less(int a, int ea, int b, int eb);
int sample_lookup(unsigned index);
int sample_interp(int x);
int sample_offset(int x);
uint16_t *copy_samples(uint16_t *dst, const uint16_t *src, int count);
uint16_t *fill_samples(uint16_t *dst, uint16_t value, int count);

int voice_divide(int a,int b);
int divide_clamped(int a,int b);
int divide_signed(int a,int b);
int voice_root(int value,int *exp);

#pragma once
#include <stdint.h>

int sum16(const int16_t *x, int n);
int mean16(const int16_t *x, int n);
int max16(const int16_t *x, int n);
int max32(const int32_t *x, int n);
int argmax16(const int16_t *x, int n);
int argmax32(const int32_t *x, int n);
int32_t sum32(const int32_t *x, int n, int *exp);
int32_t energy16(int *exp, const int16_t *x, int n);
uint32_t *pair_energy(uint32_t *out, const int16_t *x, int n);
int16_t *add16(int16_t *out, const int16_t *x, const int16_t *y, int n);
int16_t *sub16(int16_t *out, const int16_t *x, const int16_t *y, int n);
int16_t *add_sat16(int16_t *out, const int16_t *x, const int16_t *y, int n);
int16_t *sub_sat16(int16_t *out, const int16_t *x, const int16_t *y, int n);
int16_t *scale16(int16_t *out, const int16_t *x, int n, int factor, int from, int to);
int16_t *gain16(int16_t *out, const int16_t *x, int n, int factor);
int16_t *shift16(int16_t *out, const int16_t *x, int n, int shift);
int16_t *right16(int16_t *out, const int16_t *x, int n, unsigned shift);
int headroom16(const int16_t *x, int n);

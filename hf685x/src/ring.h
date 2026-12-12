#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint8_t *bytes;
    uint16_t read, write;
    int16_t capacity;
} Ring;
_Static_assert(sizeof(Ring) == 12 && offsetof(Ring, capacity) == 8, "ring ABI");

unsigned ring_used(const Ring *);
unsigned ring_put(Ring *, const uint8_t *, unsigned);
unsigned ring_force(Ring *, const uint8_t *, unsigned);
unsigned ring_take(Ring *, uint8_t *, unsigned);

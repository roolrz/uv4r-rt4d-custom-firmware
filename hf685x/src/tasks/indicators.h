#ifndef FM100_INDICATORS_H
#define FM100_INDICATORS_H
#include "router.h"

/* ARM RAM at 0x422cc0. Logical outputs, physical colours unknown. */
typedef struct {
    uint16_t flashing,on_time,off_time,reserved;
    uint32_t timer;
} FlashCycle;
typedef struct {
    uint16_t output[2];
    FlashCycle cycle[2];
} Indicators;

/* Dispatch from a Service adapter. For 0xa1c48 the last value is the
 * requested duration itself, in place of the original pointer to a local. */
int indicator_service(Indicators *,Service,unsigned entry,unsigned a,unsigned b,unsigned c);
#endif

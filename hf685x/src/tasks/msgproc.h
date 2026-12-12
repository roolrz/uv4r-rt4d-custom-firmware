#ifndef FM100_MSGPROC_H
#define FM100_MSGPROC_H
#include "router.h"

typedef struct MessageProcessor {
    /* Working RAM snapshot, offset zero corresponds to 0x400000. */
    uint8_t ram[0x30000];
    Service service;
    void (*post)(unsigned thread,const uint8_t *message,unsigned allocation);
    void (*blocks)(const uint8_t *data,unsigned count);
} MessageProcessor;
int process_frame(MessageProcessor *,const uint8_t *,unsigned size);
#endif

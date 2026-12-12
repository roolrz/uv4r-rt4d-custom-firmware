#ifndef FM100_TASK_TIMERS_H
#define FM100_TASK_TIMERS_H
#include "router.h"

typedef struct {
    uint8_t repeat,slot,owner,state;
    uint32_t next,prev,newer,older,period,tag;
    uint16_t index,reserved;
    uint32_t handle;
} TaskTimer;

typedef struct {
    uint32_t thread,head;
} TimerOwner;
typedef struct {
    uint16_t available,capacity;
    uint32_t free_head,base,lock;
} TimerPool;

typedef struct {
    TaskTimer nodes[256],tail,head;
    TimerOwner owner[9];
    TimerPool pool;
    uint32_t lock,queue[9],current;
    /* Normalized arguments for host callbacks. 0x9f73c receives the
     * message address, 0xa1c48 the duration or a period query,
     * 0xa1a48 the callback, packed owner/slot, period and flags. */
    Service emit;
    void (*post)(uint32_t queue,const uint16_t message[6]);
} TaskTimers;

void task_timers_init(TaskTimers *,Service,const uint32_t threads[9],const uint32_t queues[9]);
uint32_t task_timer(TaskTimers *,unsigned entry,unsigned a,unsigned b,unsigned c,unsigned d);
#endif

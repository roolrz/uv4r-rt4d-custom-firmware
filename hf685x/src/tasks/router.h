#ifndef FM100_ROUTER_H
#define FM100_ROUTER_H
#include <stdint.h>
typedef uint32_t (*Service)(uint32_t entry,uint32_t a,uint32_t b,uint32_t c,uint32_t d);
/* Service targets are addresses in the offline ARM model. Only meaningful
 * arguments are supplied. The callback owns the queue and timer resources. */
typedef struct {
    uint8_t call_phase, secondary_status, phase, ccl_timer[6], timer[23];
    uint16_t ccl_period, timer_mode, delay, ready_a, ready_b;
    uint32_t ccl_thread, key_thread, saved[4], busy_ticks;
    uint8_t scan, inhibit, activity, waiting, sleep_flags, mode, status;
    uint8_t channel_update, auxiliary, pending, module, reset, guard, selector;
    uint8_t key_down, special;
    uint16_t key_event;
    Service service;
    /* Optional synchronous view of the current SP message. */
    struct Session *session;
    struct Application *app;
    struct MessageProcessor *frames;
    struct Ccl *ccl;
    uint8_t *message;
    uint16_t available;
} Router;
enum Worker { SP, CCL, APP, KEY, MSGPROC };
enum { DISCARD_MESSAGE=0xa0a6c, TIMER_DELIVERED=0x7fa9c };
void sp_timer_stop(Router *,unsigned);
void sp_timer_start(Router *,unsigned,uint32_t);
void route_worker(Router *,enum Worker,uint16_t envelope,uint32_t packet,
                  uint16_t type,uint16_t inner,uint16_t length);
void key_event(Router *,unsigned key,unsigned action);
void service_tree(Router *,unsigned tree,unsigned id,unsigned packet,unsigned length);
#endif

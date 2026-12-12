#ifndef FM100_EVENTS_H
#define FM100_EVENTS_H
#include "commands.h"
#include "controller.h"
#include <stddef.h>

/* All callbacks are synchronous offline observations, including the ones
 * that stand in for the timer and mailbox. Buffers expire on return. */
typedef struct {
    uint16_t id;
    uint8_t mode, power, eligible;
} EventChannel;
typedef struct {
    Controller *controller; /* NULL traces handler boundaries only. */
    CommandFlags flags;
    uint8_t enabled, draining, alternate_call, pending_key;
    uint16_t queued;
    uint32_t timer;
    uint8_t alternate, alternate_valid, allow_mode1, monitor, blocked, inhibit, sleep_enabled;
    EventChannel active, secondary;
    uint16_t bank[16];
    uint8_t tone, option;
    unsigned (*query_mode)(unsigned selector);
    unsigned (*query_wake)(void);
    void (*send)(const uint8_t *packet, unsigned size);
    void (*post)(const uint8_t *message, unsigned size);
    uint32_t (*create_timer)(unsigned callback, unsigned interval);
    uint8_t *(*allocate)(size_t size);
    void (*discard)(uint8_t *);
    CommandCall call;
} EventState;

enum { CREATE_TIMER=0x7fb6c, START_TIMER=0x7fbb8, STOP_TIMER=0x7fbe4,
       SLEEP_CALLBACK=0x2e8dc, IDLE_INTERVAL=15000, RELEASE_PACKET=0xa0a6c };
uint16_t event_at(unsigned index);
int notification(EventState *,unsigned,uint8_t *,unsigned);
void at_reply(EventState *,uint8_t,uint8_t,uint8_t,const uint8_t *,unsigned);
void sleep_expired(EventState *);
void restart_idle(EventState *);
void cancel_idle(EventState *);
int route_event(EventState *, uint16_t kind, uint8_t *packet, size_t bytes);
#endif

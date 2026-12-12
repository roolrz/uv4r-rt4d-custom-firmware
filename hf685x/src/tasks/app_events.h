#ifndef FM100_APPLICATION_H
#define FM100_APPLICATION_H
#include "router.h"

typedef struct Application {
    /* 0x438388 and 0x4383c4. Byte arrays preserve unaligned fields. */
    uint8_t state[30],call[20],previous[20],up;
    uint8_t scanning,enabled,secondary,locked,transition,awake,notify;
    uint16_t standby,saved_channel;
    uint32_t source,notice_id;
    void (*post)(const uint8_t *,unsigned);
    const uint8_t *config; /* at least 6064 bytes */
    uint8_t *global; /* 26 bytes */
    Service service;
} Application;

int application_event(Application *,unsigned id,const uint8_t *,unsigned);
#endif

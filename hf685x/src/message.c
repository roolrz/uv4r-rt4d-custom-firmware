/* Internal message passed to the queue at 0x7eb60. Fields are native LE.
 * The incoming packet has a BE length and an eight-byte prefix. */
#include "at/frame_format.h"
#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint16_t endpoint_a, endpoint_b, type, id, length;
    uint8_t payload[];
} Message;
_Static_assert(offsetof(Message, payload) == QUEUE_HEADER_BYTES, "queue ABI");

extern void *frame_alloc(unsigned);
extern void frame_copy(void *, const void *, unsigned);
extern void frame_fill(void *, int, unsigned);
extern void alloc_failure(const char *, const char *, unsigned);
extern int queue_post(unsigned, void *, unsigned, void *);
#define DESTINATION_THREAD (*(void *volatile *)0x42eb04)

static inline __attribute__((always_inline)) void header(Message *m, unsigned id, unsigned n)
{
    m->endpoint_a = QUEUE_ENDPOINT_SP;
    m->endpoint_b = QUEUE_ENDPOINT_AT;
    m->type = QUEUE_TYPE_REQUEST;
    m->id = id;
    m->length = n;
}

void post_empty(unsigned id)
{
    Message *m = frame_alloc(QUEUE_OVERHEAD);
    if (!m)
        return;
    header(m, id, 0);
    m->payload[0] = m->payload[1] = 0xff;
    queue_post(id, m, QUEUE_OVERHEAD, DESTINATION_THREAD);
}

void post_payload(const uint8_t *packet, unsigned id)
{
    unsigned n = (packet[6] << 8) | packet[7];
    uint16_t bytes = n + QUEUE_OVERHEAD;
    Message *m = frame_alloc(bytes);
    if (!m) {
        alloc_failure((const char *)0xd1947, (const char *)0xd215b, 0x168b);
        for (;;) {}
    }
    frame_fill(m, 0xff, bytes);
    header(m, id, n);
    frame_copy(m->payload, packet + AT_HEADER_BYTES, n);
    queue_post(id, m, bytes, DESTINATION_THREAD);
}

static inline __attribute__((always_inline))
Message *request(unsigned id,unsigned length,uintptr_t name,unsigned line)
{
    Message *m=frame_alloc(length+QUEUE_OVERHEAD);
    if (!m) {
        alloc_failure((const char *)0xd1947,(const char *)name,line);
        for (;;) {}
    }
    header(m,id,length);
    m->payload[length]=m->payload[length+1]=255;
    return m;
}

static inline __attribute__((always_inline)) unsigned read_id(const uint8_t *p)
{
    return p[0] | (p[1]<<8);
}

/* 16 one-based positions select a channel ID. The receiver wants the
 * first matching zero-based index into the 256 records, defaulting to 0. */
int atc_channel(uint8_t *packet)
{
    const uint8_t *config=(const uint8_t *)0x42591e;
    Message *m=request(MSG_CHANNEL_CHANGE,6,0xd196f,0x139);
    unsigned slot=packet[AT_HEADER_BYTES];
    if (!slot || slot>16) packet[AT_HEADER_BYTES]=slot=1;
    unsigned id=read_id(config+10052+slot*2);
    m->payload[0]=m->payload[1]=0;
    m->payload[2]=slot;
    m->payload[3]=255;
    m->payload[4]=m->payload[5]=0;
    for (unsigned i=0;i<256;i++)
        if (id==read_id(config+10852+67*i)) {
            m->payload[4]=i;
            break;
        }
    return queue_post(MSG_CHANNEL_CHANGE,m,18,DESTINATION_THREAD);
}

int atc_monitor(const uint8_t *packet)
{
    Message *m=request(MSG_MONITOR,2,0xd19bf,640);
    m->payload[0]=packet[AT_HEADER_BYTES];
    m->payload[1]=0;
    return queue_post(MSG_MONITOR,m,14,DESTINATION_THREAD);
}

int atc_channel_mode(const uint8_t *packet)
{
    Message *m=request(MSG_CHANNEL_PERMISSION,2,0xd19d1,668);
    m->payload[0]=packet[AT_HEADER_BYTES]==1 ? 1 : 255;
    m->payload[1]=255;
    return queue_post(MSG_CHANNEL_PERMISSION,m,14,DESTINATION_THREAD);
}

int atc_power_save(const uint8_t *packet)
{
    Message *m=request(MSG_POWER_SAVE,1,0xd19df,0x2c3);
    m->payload[0]=packet[AT_HEADER_BYTES];
    return queue_post(MSG_POWER_SAVE,m,13,DESTINATION_THREAD);
}

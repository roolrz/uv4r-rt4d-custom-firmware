#include "at/frame_format.h"
#include "ring.h"

#define RX_RING (*(Ring *volatile *)0x423554)
#define RX_EVENT ((void *)0x423558)
#define RX_BLOCK ((uint8_t *)0x423578)
#define RX_STAGE ((uint8_t *)0x422d4e)
extern int event_init(void *, const char *, unsigned);
extern int event_wait(void *, unsigned, unsigned, int, unsigned *);
extern int event_send(void *, unsigned);
extern Ring *ring_new(unsigned);
extern void *thread_new(const char *, void (*)(void), void *, unsigned, unsigned, unsigned);
extern int thread_start(void *);
extern void serial_parse(uint8_t *, unsigned);
extern void *find_device(const char *);
extern unsigned device_read(void *, unsigned, void *, unsigned);
extern unsigned device_write(void *, unsigned, const void *, unsigned);
extern void *frame_alloc(unsigned);
extern void message_release(void *);
extern void alloc_failure(const char *, const char *, unsigned);

void serial_task(void)
{
    unsigned received;
    for (;;) {
        while (event_wait(RX_EVENT,1,5,-1,&received)) {}
        Ring *q = RX_RING;
        if (!q) return;
        unsigned n = ring_used(q);
        serial_parse(RX_BLOCK,ring_take(RX_RING,RX_BLOCK,(uint16_t)n));
    }
}

static void start_serial_thread(void *t)
{
    if (t) thread_start(t);
}

int serial_init(void)
{
    event_init(RX_EVENT,(const char *)0xd2843,0);
    void *t = thread_new((const char *)0xd284e,serial_task,0,1024,6,10);
    start_serial_thread(t);
    RX_RING = ring_new(1024);
    return 0;
}

void serial_feed(const uint8_t *src, unsigned n)
{
    Ring *q = RX_RING;
    if (!q) return;
    ring_put(q,src,(uint16_t)n);
    event_send(RX_EVENT,1);
}

void serial_read(void *dev, unsigned n)
{
    /* The caller's requested length is forwarded even for short reads. */
    device_read(dev,0,RX_STAGE,n);
    serial_feed(RX_STAGE,n);
}

unsigned serial_write(const void *src, unsigned n)
{
    return device_write(find_device((const char *)0xd281a),0,src,n);
}

/* Takes ownership of the input, including a non-null empty packet. */
void serial_send(uint8_t *payload, unsigned n)
{
    unsigned size = (uint16_t)(n+WRAP_OVERHEAD);
    uint8_t *frame = frame_alloc(size);
    if (!frame) {
        alloc_failure((const char *)0xd1947,(const char *)0xd2833,516);
        for (;;) {}
    }
    frame[0] = frame[1] = WRAP_MARKER;
    frame[2] = n;
    frame[3] = n >> 8;
    for (unsigned i = 0; i < n; i++) frame[WRAP_HEADER_BYTES+i] = payload[i];
    frame[n+WRAP_HEADER_BYTES] = WRAP_END_FIRST;
    frame[n+WRAP_HEADER_BYTES+1] = WRAP_END_LAST;
    serial_write(frame,size);
    if (payload) message_release(payload);
    message_release(frame);
}

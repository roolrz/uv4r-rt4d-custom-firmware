/* The four-byte queue slot carries a pointer. 0x42eb04 is an array of
 * thread handles. The queue objects are selected through a second table. */
#include "at/frame_format.h"
#include <stdint.h>
extern int mq_recv(void *, void *, unsigned, int);
extern int mq_send(void *, const void *, unsigned);
extern void app_dispatch(void *);
extern void uart_receive(void *);
extern void message_release(void *);
extern void msg_900(void *);
extern void msg_700(void *);
extern void ccl_dispatch(unsigned, void *, uint16_t);
extern void sp_dispatch(unsigned, void *, uint16_t);
extern void key_dispatch(unsigned, void *, uint16_t);

void process_message(void *ptr)
{
    uint16_t source = *(const uint16_t *)ptr;
    if (source == QUEUE_ENDPOINT_DIGITAL)
        msg_900(ptr);
    else if (source == QUEUE_ENDPOINT_ANALOG)
        msg_700(ptr);
    message_release(ptr);
}

#define ADAPTER(name, dispatch) \
    void name(void *ptr) { \
        const uint16_t *header = ptr; \
        dispatch(header[3], ptr, (uint16_t)(header[4] + QUEUE_OVERHEAD)); \
    }
ADAPTER(process_ccl, ccl_dispatch)
ADAPTER(process_sp, sp_dispatch)
ADAPTER(process_key, key_dispatch)

#define WORKER(name, queue, process) \
    void name(void) { \
        void *ptr; \
        for (;;) \
            if (!mq_recv((void *)queue, &ptr, sizeof ptr, -1)) \
                process(ptr); \
    }
WORKER(worker_sp,      0x42ed4c, process_sp)
WORKER(worker_msgproc, 0x42f450, process_message)
WORKER(worker_ccl,     0x42ed80, process_ccl)
WORKER(worker_app,     0x42ea9c, app_dispatch)
WORKER(worker_atc,     0x42ead0, uart_receive)
WORKER(worker_key,     0x42f3e8, process_key)

unsigned worker_flag(void) { return *(volatile uint8_t *)0x41b906; }

void *queue_lookup(void *thread)
{
    void **threads = (void **)0x42eb04;
    void **queues = (void **)0x42ed28;
    for (unsigned i = 0; i < 9; i++)
        if (threads[i] == thread)
            return queues[i];
    return 0;
}

int queue_post(unsigned id, void *packet, unsigned bytes, void *thread)
{
    (void)id;
    (void)bytes;
    return mq_send(queue_lookup(thread), &packet, sizeof packet);
}

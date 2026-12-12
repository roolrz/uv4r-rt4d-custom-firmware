#include <stdint.h>
typedef void (*Worker)(void);
extern void worker_sp(void), worker_ccl(void), worker_msgproc(void);
extern void worker_atc(void), worker_app(void), worker_key(void);
extern int mq_init(void *, const char *, void *, unsigned, unsigned, uint8_t);
extern void *thread_new(const char *, Worker, void *, unsigned, unsigned, unsigned);
extern int thread_start(void *);
extern void frame_log(const char *);
extern unsigned worker_flag(void);

#define THREADS ((void **)0x42eb04)
#define QUEUES ((void **)0x42ed28)

static void publish(unsigned slot, void *thread, const char *error)
{
    THREADS[slot] = thread;
    if (thread)
        thread_start(thread);
    else
        frame_log(error);
}

/* Six entry points share queue geometry and a five-tick quantum.
 * Slots 2 and 5 have no creator here. Slot 6 is left untouched. */
#define CREATE(fn, index, q, qname, pool, name, stack, priority, error) \
    void create_##fn(void) { \
        mq_init((void *)q, (const char *)qname, (void *)pool, 4, 512, 0); \
        void *t = thread_new((const char *)name, worker_##fn, 0, stack, priority, 5); \
        publish(index, t, (const char *)error); \
    }

CREATE(sp,      0, 0x42ed4c, 0xd326e, 0x42eb28, 0xd3277, 5120,  7, 0xd327a)
CREATE(msgproc, 3, 0x42f450, 0xd3234, 0x42f484, 0xd3242, 3072, 10, 0xd324a)
CREATE(ccl,     1, 0x42ed80, 0xd31dc, 0x42f684, 0xd31e6, 3072,  8, 0xd31ea)
CREATE(app,     7, 0x42ea9c, 0xd3180, 0x42edb4, 0xd318a, 3072, 11, 0xd318e)
CREATE(atc,     4, 0x42ead0, 0xd31ae, 0x42efb4, 0xd31b8, 6144, 10, 0xd31bc)
CREATE(key,     8, 0x42f3e8, 0xd320a, 0x42f1e8, 0xd241a, 1024,  8, 0xd3214)

void select_region(uint32_t id)
{
    *(uint32_t *)0x400410 = id == 0xb4016 ? 0x3f0000 : id == 0xb4017 ? 0x7f0000 : 0x1f0000;
    *(uint32_t *)0x400414 = 0x10000;
    *(uint32_t *)0x4176c4 = 0;
}

/* Preserve the observed call sequence. Address suffixes mark services whose
 * role is still unknown, including the two rate-like parameters. */
extern void init_4d8cc(void), init_9c260(void), init_40260(void), init_7f290(void);
extern void init_4cab8(void), init_4d150(void), init_47cf4(void), init_484c4(void);
extern void init_40084(void), init_94430(void), init_40200(void);
extern void init_9873c(unsigned), init_483f8(unsigned), init_40118(unsigned), init_4019c(unsigned);
extern int init_3f1c8(void);

void start_services(void)
{
    QUEUES[0] = (void *)0x42ed4c;
    QUEUES[1] = (void *)0x42ed80;
    QUEUES[2] = (void *)0x42f1b4;
    QUEUES[3] = (void *)0x42f450;
    QUEUES[4] = (void *)0x42ead0;
    QUEUES[5] = (void *)0x42f41c;
    QUEUES[7] = (void *)0x42ea9c;
    QUEUES[8] = (void *)0x42f3e8;
    THREADS[0] = (void *)0x41b920;
    THREADS[1] = (void *)0x41b910;
    THREADS[2] = (void *)0x41b924;
    THREADS[3] = (void *)0x41b91c;
    THREADS[4] = (void *)0x41b90c;
    THREADS[5] = (void *)0x41b914;
    THREADS[7] = (void *)0x41b908;
    THREADS[8] = (void *)0x41b918;
    if (worker_flag() == 2) {
        create_app();
        create_sp();
        init_4d8cc();
        init_9c260();
        create_key();
        init_40260();
        return;
    }
    init_7f290();
    create_sp();
    create_ccl();
    create_atc();
    create_msgproc();
    create_app();
    create_key();
    init_4cab8();
    init_4d150();
    init_9c260();
    if (!init_3f1c8())
        return;
    init_47cf4();
    init_9873c(50);
    init_4d8cc();
    init_484c4();
    init_483f8(1);
    init_40084();
    init_40118(24000);
    init_4019c(8000);
    init_94430();
    init_40200();
}

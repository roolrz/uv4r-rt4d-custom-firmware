#include "kernel.h"

static void print(const char *s)
{
    while (*s)
        RAM(uint32_t, 0x101f1000) = *s++;
}

static void trace(uint32_t n)
{
    for (int i = 28; i >= 0; i -= 4)
        RAM(uint32_t, 0x101f1000) = "0123456789abcdef"[(n >> i) & 15];
    print("\n");
}

#define CHECK(x) do { if (!(x)) { print("FAIL " #x "\n"); for (;;) {} } } while (0)

static void reset(void)
{
    __asm__ volatile ("mov r0, #0x10000\n add r0, r0, #0x1dc\n blx r0\n mov r0, #0x10000\n add r0, r0, #0x1fc\n blx r0"
                      ::: "r0", "r1", "r2", "r3", "r4", "lr", "cc", "memory");
    scheduler_init();
    timer_system_init();
    CHECK(!CURRENT && !READY_MASK && RUN_PRIORITY == 31);
}

static Thread a, b;
static uint8_t stacks[2][4096] __attribute__((aligned(8)));
static volatile unsigned step, events;

static void record(void *arg)
{
    events = events * 10 + (unsigned)arg;
}

static void test_timers(void)
{
    Timer x, y, z;
    TICKS = UINT32_MAX - 2;
    timer_init(&x, "x", record, (void *)1, 4, ACTIVE);
    timer_init(&y, "y", record, (void *)2, 2, PERIODIC);
    timer_init(&z, "z", record, (void *)3, 4, 0);
    CHECK(timer_stop(&x) == -1 && x.object.type == (STATIC_OBJECT | TIMER));
    timer_start(&x);
    timer_start(&y);
    timer_start(&z);
    CHECK(next_deadline() == UINT32_MAX && HARD_LIST->next == &y.pending);
    TICKS++;
    timer_check();
    CHECK(events == 0);
    TICKS++;
    timer_check();
    CHECK(events == 2 && next_deadline() == 1);
    uint32_t v = 0;
    /* Keep the raw ABI selectors independent of the model header. */
    timer_control(&x, 1, &v);
    CHECK(v == 4);
    timer_control(&x, 2, &v);
    CHECK(v == 2);
    TICKS += 2;
    timer_check();
    CHECK(events == 2132 && next_deadline() == 3);
    CHECK(timer_stop(&y) == 0 && next_deadline() == UINT32_MAX);
    timer_detach(&x);
    timer_detach(&y);
    timer_detach(&z);
    print("wrap, FIFO, periodic OK\n");
}

static void start_pair(Callback one, Callback two)
{
    CHECK(!thread_init(&a, "abcdefghijk", one, &a, stacks[0], 4096, 8, 2));
    CHECK(!thread_init(&b, "b", two, &b, stacks[1], 4096, 8, 2));
    CHECK(a.sp == &stacks[0][4096 - 64] && a.stack[0] == '#');
    uint32_t *frame = a.sp;
    CHECK(frame[0] == 0x13 && frame[1] == (uint32_t)&a);
    CHECK(frame[14] == (uint32_t)thread_exit && frame[15] == (uint32_t)one);
    for (int i = 2; i <= 13; i++)
        CHECK(frame[i] == 0xdeadbeef);
    CHECK(!thread_start(&a) && !thread_start(&b));
    CHECK(READY_MASK == 256 && READY_LIST[8].next == &a.queue);
}

static void test_scheduler(void)
{
    start_pair(record, record);
    CURRENT = &a;
    IRQ_DEPTH = 1;
    tick();
    CHECK(CURRENT == &a && a.ticks_left == 1);
    tick();
    CHECK(CURRENT == &b && a.ticks_left == 2);
    CHECK(RAM(void **, 0x4385f4) == &a.sp && RAM(void **, 0x4385f0) == &b.sp);
    lock_scheduler();
    lock_scheduler();
    CHECK(!thread_suspend(&b) && thread_suspend(&b) == -1);
    unlock_scheduler();
    CHECK(CURRENT == &b);
    unlock_scheduler();
    CHECK(CURRENT == &a && thread_self() == &a);
    uint8_t priority = 3;
    thread_control(&b, 2, &priority);
    CHECK(!thread_resume(&b) && thread_resume(&b) == -1);
    schedule();
    CHECK(CURRENT == &b && RUN_PRIORITY == 3 && READY_MASK == 264);
    thread_delete(&a);
    CHECK(DEAD_LIST->next == &a.queue && READY_MASK == 8);
    timer_worker_init();
    idle_init();
    CHECK(READY_MASK == 0x80000048);
    Timer t;
    timer_init(&t, "soft", record, (void *)5, 1, SOFT);
    timer_start(&t);
    tick();
    CHECK(events == 2132);
    soft_check();
    CHECK(events == 21325 && !LOCK_DEPTH);
    print("IRQ deferral, scheduler locks, soft timer OK\n");
}

static MessageQueue queue;
static uint32_t cells[4];
static void test_queue(void)
{
    uint32_t in = 0x12345678, out = 0;
    CHECK(!mq_init(&queue, "mq", cells, 3, sizeof cells, FIFO));
    CHECK(queue.width == 4 && queue.capacity == 2);
    CHECK(mq_recv(&queue, &out, 4, 0) == TIMEOUT);
    CHECK(mq_send(&queue, &in, 5) == -1);
    CHECK(!mq_send(&queue, &in, 4));
    in++;
    CHECK(!mq_send(&queue, &in, 4));
    CHECK(mq_send(&queue, &in, 4) == -3);
    CHECK(!mq_recv(&queue, &out, 2, 0) && out == 0x5678);
    CHECK(!mq_recv(&queue, &out, 4, 0) && out == in);
    CHECK(!queue.count && !queue.first && !queue.last);
    print("queue capacity, FIFO, short receive and full/empty errors OK\n");
}

static Event event;
static Mutex m;
static Semaphore sem;

static void first(void *arg)
{
    CHECK(arg == &a && !step);
    mutex_init(&m, "lock", BY_PRIORITY);
    sem_init(&sem, "sem", 1, FIFO);
    CHECK(!sem_take(&sem, 0) && sem_take(&sem, 0) == TIMEOUT);
    CHECK(!mutex_take(&m, 0) && !mutex_take(&m, 0) && m.depth == 2);
    CHECK(!mutex_give(&m) && m.depth == 1);
    step = 1;
    thread_yield();
    CHECK(step == 2 && CURRENT == &a);
    CHECK(a.priority == 3 && m.owner == &a && m.waiting.next == &b.queue);
    CHECK(!mutex_give(&m) && a.priority == 8);
    CHECK(sem.waiting.next == &b.queue && !m.owner);
    CHECK(!sem_give(&sem));
    CHECK(b.priority == 8 && sem.count == 0);
    step = 3;
    thread_delay(2);
    CHECK(step == 4 && !a.error && CURRENT == &a);
    step = 5;
    uint32_t result;
    CHECK(!mq_recv(&queue, &result, 4, 5) && result == 0x87654321);
    CHECK(!(a.timer.object.flags & ACTIVE));
    step = 6;
    CHECK(mq_recv(&queue, &result, 4, 1) == TIMEOUT);
    CHECK(!event_init(&event,"rx",FIFO) && event.object.type == (STATIC_OBJECT|EVENT));
    CHECK(event_send(&event,0)==-1 && event_wait(&event,0,1,0,0)==-1);
    for (unsigned flags=0; flags<8; flags++) {
        for (unsigned mask=1; mask<16; mask++) {
            event.bits = 5;
            result = 0xffffffff;
            unsigned hit = flags&1 ? (mask&5)==mask : (flags&2) && (mask&5);
            CHECK(event_wait(&event,mask,flags,0,&result)==(hit ? 0 : TIMEOUT));
            CHECK(result==(hit ? mask&5 : 0xffffffff));
            CHECK(event.bits==(hit && (flags&4) ? 5&~mask : 5));
        }
    }
    event.bits = 0;
    step = 7;
    CHECK(!event_wait(&event,3,ALL_BITS|CLEAR_BITS,-1,&result));
    CHECK(result==3 && !event.bits);
    step = 8;
    CHECK(!event_wait(&event,5,ANY_BIT|CLEAR_BITS,5,&result));
    CHECK(result==4 && event.bits==2 && !(a.timer.object.flags & ACTIVE));
    step = 9;
    CHECK(event_wait(&event,1,ALL_BITS,1,0)==TIMEOUT);
    step = 10;
}

static void second(void *arg)
{
    CHECK(arg == &b && step == 1);
    CHECK(mutex_give(&m) == -1 && mutex_take(&m, 0) == TIMEOUT);
    uint8_t priority = 3;
    thread_control(&b, 2, &priority);
    step = 2;
    CHECK(!mutex_take(&m, -1) && m.owner == &b);
    CHECK(!mutex_give(&m) && !sem_take(&sem, 5));
    CHECK(!(b.timer.object.flags & ACTIVE));
    priority = 8;
    thread_control(&b, 2, &priority);
    print("mutex inheritance, handoff, semaphore wake OK\n");
    thread_yield();
    CHECK(step == 3 && a.state == WAIT);
    step = 4;
    tick();
    tick();
    thread_yield();
    CHECK(step == 5 && a.state == WAIT);
    unsigned value = 0x87654321;
    CHECK(!mq_send(&queue, &value, 4));
    thread_yield();
    CHECK(step == 6 && a.state == WAIT);
    tick();
    thread_yield();
    CHECK(step==7 && a.state==WAIT);
    CHECK(!event_send(&event,1) && a.state==WAIT);
    CHECK(!event_send(&event,2));
    thread_yield();
    CHECK(step==8 && a.state==WAIT);
    CHECK(!event_send(&event,6));
    thread_yield();
    CHECK(step==9 && a.state==WAIT);
    tick();
    thread_yield();
    CHECK(step==10 && a.state==CLOSED && CURRENT==&b);
    print("event mask matrix, blocking AND/OR, clear and timeout OK\n");
    print("queue wake, timer cancellation and timeout OK\n");
    print("ARM context switch, timed sleep, return through LR OK\ndone\n");
    for (;;) {}
}

static void test_heap(void)
{
    Heap *h = PRIMARY_HEAP;
    FALLBACK_HEAP = (Heap *)0x460000;
    heap_init(h, "one", (void *)0x470000, 8192);
    heap_init(FALLBACK_HEAP, "two", (void *)0x480000, 16384);
    CHECK(h->available == 8144 && !heap_alloc(h, 8144));
    CHECK(!system_heap_init((void *)0x490000, (void *)0x490200));
    uint8_t *z = system_calloc(8, 12);
    CHECK(z == (uint8_t *)0x490018);
    for (unsigned i = 0; i < 96; i++) {
        CHECK(!z[i]);
        z[i] = i;
    }
    z = system_resize(z, 9000);
    CHECK(z == (uint8_t *)0x480018);
    for (unsigned i = 0; i < 96; i++)
        CHECK(z[i] == i);
    CHECK(!system_resize(z, 50000) && z[11] == 11);
    CHECK(!system_resize(z, 0));
    CHECK(SYSTEM_HEAP->available == 464 && FALLBACK_HEAP->available == 16336);
    system_free(system_resize(NULL, 48));
    print("system heap, cross-heap resize and failure preservation OK\n");
    void *large = allocate(9000);
    CHECK(large == (void *)0x480018);
    release(large);
    CHECK(!allocate(20000));
    static uint8_t *slots[32];
    uint32_t seed = 5, signature = 0;
    for (unsigned i = 0; i < 4096; i++) {
        seed = seed * 1664525u + 1013904223u;
        unsigned k = seed >> 27;
        unsigned bytes = (seed & 3) ? (seed >> 5) & 511 : 0;
        uint8_t *p = heap_resize(h, slots[k], bytes);
        if (p && slots[k])
            CHECK(*p == k);
        if (p)
            *p = k;
        if (p || !bytes)
            slots[k] = p;
        signature = signature * 31u + (uintptr_t)p + h->available + h->peak;
    }
    trace(signature);
    for (unsigned i = 0; i < 32; i++)
        heap_free(slots[i]);
    CHECK(h->available == 8144 && h->first == h->free_head->free_next);
    Timer *t = timer_new("dyn", record, NULL, 5, 0);
    CHECK(t && !is_static(&t->object));
    timer_delete(t);
    Mutex *lock = mutex_new("dyn", FIFO);
    CHECK(lock && lock->available);
    mutex_delete(lock);
    Semaphore *s = sem_new("dyn", 2, FIFO);
    CHECK(s && s->count == 2);
    object_delete(&s->object);
    CHECK(!thread_new("fail", record, NULL, 20000, 2, 8));
    Thread *worker = thread_new("worker", record, NULL, 1024, 2, 8);
    CHECK(worker && !thread_start(worker));
    idle_init();
    CURRENT = (Thread *)0x420a60;
    thread_delete(worker);
    idle_cleanup();
    CHECK(DEAD_LIST->next == DEAD_LIST && h->available == 8144);
    print("4096 heap operations, fallback, dynamic objects and cleanup OK\n");
}

void test(void)
{
    reset();
    CHECK(first_set(0) == 0);
    for (unsigned i = 0; i < 32; i++)
        CHECK(first_set(1u << i) == i + 1);
    for (unsigned i = 0; i < 10; i++)
        trace(class_lookup(i)->size);
    CHECK(!class_lookup(10) && class_lookup(0)->size == sizeof(Thread));
    CHECK(ms_ticks(-1) == UINT32_MAX && ms_ticks(50) == 50);
    trace(ms_ticks(2147484));
    test_heap();
    reset();
    test_timers();
    reset();
    test_scheduler();
    reset();
    test_queue();
    start_pair(first, second);
    scheduler_start();
    CHECK(0);
}

__asm__(".global _start\n_start:\n ldr sp, =0x600000\n b test\n");

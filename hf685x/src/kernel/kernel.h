#ifndef FM100_KERNEL_H
#define FM100_KERNEL_H

/* FM100B 1.2.0.32, ARM state, 32-bit ABI. No host pointers. */
#include <stdint.h>
#include <stddef.h>

typedef struct Link { struct Link *next, *prev; } Link;
typedef void (*Callback)(void *);
typedef struct {
    char name[8];
    uint8_t type, flags;
    uint16_t reserved;
    Link objects;
} Object;

typedef struct {
    Object object;
    Link pending;
    Callback expire;
    void *arg;
    uint32_t period, deadline;
} Timer;

typedef struct Thread {
    Object object;
    Link queue;
    void *sp;
    Callback entry;
    void *arg;
    uint8_t *stack;
    uint32_t bytes;
    int error;
    uint8_t state, priority, initial_priority, unknown;
    uint32_t mask, event_mask;
    uint8_t event_flags, reserved[3];
    uint32_t quantum, ticks_left;
    Timer timer;
    Callback cleanup;
    uint32_t user;
} Thread;

typedef struct {
    uint8_t type, reserved[3];
    Link objects;
    uint32_t size;
} Class;

_Static_assert(sizeof(Object) == 20 && sizeof(Class) == 16, "object layout");
_Static_assert(sizeof(Timer) == 44 && offsetof(Timer, deadline) == 40, "timer layout");
_Static_assert(sizeof(Thread) == 128 && offsetof(Thread, queue) == 20, "thread layout");
_Static_assert(offsetof(Thread, sp) == 28 && offsetof(Thread, state) == 52, "scheduler ABI");
_Static_assert(offsetof(Thread, mask) == 56 && offsetof(Thread, timer) == 76, "thread timer");
_Static_assert(offsetof(Thread, cleanup) == 120, "cleanup callback");

enum { THREAD = 0, TIMER = 9, STATIC_OBJECT = 128, READY = 1, WAIT = 2, CLOSED = 4,
       STATE = 15, ACTIVE = 1, PERIODIC = 2, SOFT = 4, TIMEOUT = -2, PRIORITIES = 32 };

#define MEMBER(ptr, type, field) ((type *)((uint8_t *)(ptr) - offsetof(type, field)))
#define RAM(type, address) (*(type volatile *)(address))
/* Shared kernel hooks in the guest RAM image. */
#define BEFORE_TAKE RAM(Callback, 0x43866c)
#define AFTER_TAKE RAM(Callback, 0x438668)
#define BEFORE_GIVE RAM(Callback, 0x438664)
#define OBJECT_ATTACH_HOOK RAM(Callback, 0x420d7c)
#define OBJECT_DETACH_HOOK RAM(Callback, 0x420d80)
#define THREAD_SETUP_HOOK RAM(Callback, 0x420d8c)
#define THREAD_SUSPEND_HOOK RAM(Callback, 0x420d94)
#define THREAD_RESUME_HOOK RAM(Callback, 0x420d90)
#define TIMER_EXPIRY_HOOK RAM(Callback, 0x420dac)

#define CURRENT RAM(Thread *, 0x438680)
#define READY_MASK RAM(uint32_t, 0x438670)
#define READY_LIST ((Link *)0x438684)
#define DEAD_LIST ((Link *)0x438674)
#define LOCK_DEPTH RAM(int16_t, 0x420d88)
#define RUN_PRIORITY RAM(uint8_t, 0x43867c)
#define IRQ_DEPTH RAM(uint8_t, 0x4385fc)
#define TICKS RAM(uint32_t, 0x420a5c)
#define SOFT_THREAD ((Thread *)0x420db0)
#define HARD_LIST ((Link *)0x420da4)
#define SOFT_LIST ((Link *)0x420d9c)

static inline void reset_link(Link *n) { n->next = n->prev = n; }
static inline void insert_after(Link *p, Link *n)
{
    n->next = p->next;
    n->prev = p;
    p->next->prev = n;
    p->next = n;
}

void unlink_node(Link *);
void hook(Callback fn, void *arg);
extern uint32_t irq_save(void);
extern void irq_restore(uint32_t);
extern void context_switch(void **, void **);
extern void first_context(void **);
extern void defer_context(void **, void **);
extern void *allocate(uint32_t);
extern void release(void *);
extern void log_text(const char *, ...);
extern void copy_name(char *, const char *, unsigned);
extern void *fill_bytes(void *, int, unsigned);
extern void tick_changed(void);
extern void idle_cleanup(void);
extern void idle_wait(void);
extern int application(void);
extern void board_start(void);

void object_init(Object *, unsigned, const char *);
Object *object_new(unsigned, const char *);
void object_detach(Object *);
void object_delete(Object *);
unsigned is_static(Object *);
void ready_add(Thread *);
void ready_remove(Thread *);
void scheduler_init(void);
void scheduler_start(void);
void schedule(void);
void lock_scheduler(void);
void unlock_scheduler(void);
unsigned first_set(uint32_t);
void *make_stack(Callback, void *, uint8_t *, void (*)(void));
int thread_init(Thread *, const char *, Callback, void *, uint8_t *, unsigned, uint8_t, unsigned);
Thread *thread_new(const char *, Callback, void *, unsigned, uint8_t, unsigned);
int thread_start(Thread *);
int thread_resume(Thread *);
int thread_suspend(Thread *);
int thread_yield(void);
int thread_delay(uint32_t);
uint32_t ms_ticks(int32_t);
void timer_init(Timer *, const char *, Callback, void *, uint32_t, uint8_t);
int timer_start(Timer *);
int timer_stop(Timer *);
int timer_detach(Timer *);
int timer_control(Timer *, int, uint32_t *);
void timer_check(void);
void timer_system_init(void);
void timer_worker_init(void);
void idle_init(void);
Class *class_lookup(unsigned);
uint32_t get_ticks(void);
void set_ticks(uint32_t);
void tick(void);
void thread_exit(void);
Thread *thread_self(void);
int thread_control(Thread *, int, const uint8_t *);
int thread_delete(Thread *);
int thread_sleep(uint32_t);
int thread_mdelay(int32_t);
uint32_t next_deadline(void);
void soft_check(void);
Timer *timer_new(const char *, Callback, void *, uint32_t, uint8_t);
int timer_delete(Timer *);
typedef struct {
    Object object;
    Link waiting;
    uint16_t count;
} Semaphore;
typedef struct {
    Object object;
    Link waiting;
    uint16_t available;
    uint8_t saved_priority, depth;
    Thread *owner;
} Mutex;
_Static_assert(sizeof(Semaphore) == 32 && offsetof(Semaphore, count) == 28, "sem ABI");
_Static_assert(sizeof(Mutex) == 36 && offsetof(Mutex, owner) == 32, "mutex ABI");
typedef struct { Object object; Link waiting; uint32_t bits; } Event;
_Static_assert(sizeof(Event) == 32 && offsetof(Thread,event_mask)==60 &&
               offsetof(Thread,event_flags)==64, "event ABI");
enum { EVENT = 3, ALL_BITS = 1, ANY_BIT = 2, CLEAR_BITS = 4 };
int event_init(Event *, const char *, uint8_t);
int event_send(Event *, uint32_t);
int event_wait(Event *, uint32_t, uint8_t, int32_t, uint32_t *);

enum { FIFO = 0, BY_PRIORITY = 1, SEMAPHORE = 1, MUTEX = 2 };
int wake_all(Link *);
int wait_enqueue(Link *, Thread *, unsigned);
int sem_init(Semaphore *, const char *, unsigned, uint8_t);
Semaphore *sem_new(const char *, unsigned, uint8_t);
int sem_take(Semaphore *, int32_t);
int sem_give(Semaphore *);
int mutex_init(Mutex *, const char *, uint8_t);
Mutex *mutex_new(const char *, uint8_t);
int mutex_delete(Mutex *);
int mutex_take(Mutex *, int32_t);
int mutex_give(Mutex *);
typedef struct Heap Heap;
typedef struct Block {
    uint32_t tag;
    Heap *heap;
    struct Block *next, *prev, *free_next, *free_prev;
} Block;
struct Heap {
    Object object;
    void *base;
    unsigned size, available, peak;
    Block *first, *free_head;
    Block sentinel;
    Semaphore lock;
};
_Static_assert(sizeof(Block) == 24 && sizeof(Heap) == 100, "heap ABI");
_Static_assert(offsetof(Heap, lock) == 68, "heap lock");
#define PRIMARY_HEAP ((Heap *)0x4204e4)
#define FALLBACK_HEAP RAM(Heap *, 0x40eb40)
int heap_init(Heap *, const char *, void *, unsigned);
void *heap_alloc(Heap *, unsigned);
void heap_free(void *);
void *heap_resize(Heap *, void *, unsigned);
typedef struct Node { struct Node *next; uint8_t data[]; } Node;
typedef struct {
    Object object;
    Link waiting;
    void *storage;
    uint16_t width, capacity, count;
    Node *first, *last, *available;
} MessageQueue;
_Static_assert(sizeof(MessageQueue) == 52 && offsetof(MessageQueue, first) == 40, "queue ABI");
int mq_init(MessageQueue *, const char *, void *, unsigned, unsigned, uint8_t);
int mq_send(MessageQueue *, const void *, unsigned);
int mq_recv(MessageQueue *, void *, unsigned, int32_t);
#define SYSTEM_HEAP ((Heap *)0x438600)
int system_heap_init(void *, void *);
void *system_alloc(unsigned);
void system_free(void *);
void *system_resize(void *, unsigned);
void *system_calloc(unsigned, unsigned);
#endif

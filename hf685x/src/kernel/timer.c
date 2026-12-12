#include "../timer_ops.h"
#include "kernel.h"

#define TIMER_INSERT_COUNT     0x420d98
#define TIMER_WORKER_STACK     0x420e30

/* Original ARM cmn #0x80000002 followed by bhi excludes the half-range
 * boundary and the preceding tick. All differences wrap as uint32_t. */
#define MAX_DELTA 0x7ffffffeu

void timer_unlink(Timer *t) { unlink_node(&t->pending); }

static void setup(Timer *t, Callback fn, void *arg, uint32_t period, uint8_t flags)
{
    t->object.flags = flags & ~ACTIVE;
    t->deadline = 0;
    t->period = period;
    t->expire = fn;
    t->arg = arg;
    reset_link(&t->pending);
}

void timer_init(Timer *t, const char *name, Callback fn, void *arg, uint32_t period, uint8_t flags)
{
    object_init(&t->object, TIMER, name);
    setup(t, fn, arg, period, flags);
}

static void remove_pending(Timer *t)
{
    uint32_t key = irq_save();
    timer_unlink(t);
    irq_restore(key);
}

int timer_detach(Timer *t)
{
    remove_pending(t);
    object_detach(&t->object);
    return 0;
}

Timer *timer_new(const char *name, Callback fn, void *arg, uint32_t period, uint8_t flags)
{
    Timer *t = (Timer *)object_new(TIMER, name);
    if (t)
        setup(t, fn, arg, period, flags);
    return t;
}

int timer_delete(Timer *t)
{
    remove_pending(t);
    object_delete(&t->object);
    return 0;
}

int timer_start(Timer *t)
{
    uint32_t key = irq_save();
    timer_unlink(t);
    t->object.flags &= ~ACTIVE;
    irq_restore(key);
    hook(AFTER_TAKE, t);
    t->deadline = TICKS + t->period;
    key = irq_save();
    Link *head = (t->object.flags & SOFT) ? SOFT_LIST : HARD_LIST;
    Link *p = head;
    while (p->next != head) {
        uint32_t delta = MEMBER(p->next, Timer, pending)->deadline - t->deadline;
        if (delta && delta <= MAX_DELTA)
            break;
        p = p->next;
    }
    RAM(uint32_t, TIMER_INSERT_COUNT)++;
    insert_after(p, &t->pending);
    t->object.flags |= ACTIVE;
    irq_restore(key);
    if ((t->object.flags & SOFT) && (SOFT_THREAD->state & STATE) != READY) {
        thread_resume(SOFT_THREAD);
        schedule();
    }
    return 0;
}

int timer_stop(Timer *t)
{
    if (!(t->object.flags & ACTIVE))
        return -1;
    hook(BEFORE_GIVE, t);
    remove_pending(t);
    t->object.flags &= ~ACTIVE;
    return 0;
}

int timer_control(Timer *t, int op, uint32_t *value)
{
    switch (op) {
    case TIMER_SET_PERIOD: t->period = *value; break;
    case TIMER_GET_PERIOD: *value = t->period; break;
    case TIMER_GET_REMAINING: *value = t->deadline - TICKS; break;
    case TIMER_RUN_ONCE: t->object.flags &= ~PERIODIC; break;
    case TIMER_RUN_PERIODIC: t->object.flags |= PERIODIC; break;
    }
    return 0;
}

static void rearm(Timer *t)
{
    unsigned flags = t->object.flags;
    t->object.flags &= ~ACTIVE;
    if ((flags & (ACTIVE | PERIODIC)) == (ACTIVE | PERIODIC))
        timer_start(t);
}

void timer_check(void)
{
    uint32_t now = TICKS;
    uint32_t key = irq_save();
    while (HARD_LIST->next != HARD_LIST) {
        Timer *t = MEMBER(HARD_LIST->next, Timer, pending);
        if (now - t->deadline > MAX_DELTA)
            break;
        hook(TIMER_EXPIRY_HOOK, t);
        timer_unlink(t);
        t->expire(t->arg);
        now = TICKS;
        rearm(t);
    }
    irq_restore(key);
}

static uint32_t first_deadline(Link *head)
{
    return head->next == head ? UINT32_MAX : MEMBER(head->next, Timer, pending)->deadline;
}

uint32_t next_deadline(void) { return first_deadline(HARD_LIST); }

void soft_check(void)
{
    uint32_t now = TICKS;
    lock_scheduler();
    Link *p = SOFT_LIST->next;
    while (p != SOFT_LIST) {
        Timer *t = MEMBER(p, Timer, pending);
        if (now - t->deadline > MAX_DELTA)
            break;
        hook(TIMER_EXPIRY_HOOK, t);
        p = p->next;
        timer_unlink(t);
        unlock_scheduler();
        t->expire(t->arg);
        now = TICKS;
        lock_scheduler();
        rearm(t);
    }
    unlock_scheduler();
}

void timer_worker(void *unused)
{
    (void)unused;
    for (;;) {
        uint32_t deadline = first_deadline(SOFT_LIST);
        if (deadline == UINT32_MAX) {
            thread_suspend(CURRENT);
            schedule();
        } else {
            uint32_t delta = deadline - TICKS;
            if (delta <= MAX_DELTA)
                thread_delay(delta);
        }
        soft_check();
    }
}

void timer_system_init(void) { reset_link(HARD_LIST); }

void timer_worker_init(void)
{
    reset_link(SOFT_LIST);
    thread_init(SOFT_THREAD, "timer", timer_worker, NULL, (uint8_t *)TIMER_WORKER_STACK, 4096, 6, 10);
    thread_start(SOFT_THREAD);
}

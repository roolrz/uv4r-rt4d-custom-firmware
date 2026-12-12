#include "kernel.h"

void thread_exit(void)
{
    Thread *t = CURRENT;
    uint32_t key = irq_save();
    ready_remove(t);
    t->state = CLOSED;
    timer_detach(&t->timer);
    if (is_static(&t->object) && !t->cleanup)
        object_detach(&t->object);
    else
        insert_after(DEAD_LIST, &t->queue);
    irq_restore(key);
    schedule();
}

void thread_timeout(void *arg)
{
    Thread *t = arg;
    t->error = TIMEOUT;
    unlink_node(&t->queue);
    ready_add(t);
    schedule();
}

int thread_setup(Thread *t, Callback entry, void *arg, uint8_t *stack,
                 unsigned bytes, uint8_t priority, unsigned slice)
{
    reset_link(&t->queue);
    t->stack = stack;
    t->bytes = bytes;
    t->entry = entry;
    t->arg = arg;
    fill_bytes(stack, '#', bytes);
    t->sp = make_stack(entry, arg, stack + bytes - 4, thread_exit);
    t->initial_priority = t->priority = priority;
    t->mask = t->error = t->state = t->user = 0;
    t->cleanup = NULL;
    t->quantum = t->ticks_left = slice;
    timer_init(&t->timer, t->object.name, thread_timeout, t, 0, 0);
    hook(THREAD_SETUP_HOOK, t);
    return 0;
}

int thread_init(Thread *t, const char *name, Callback entry, void *arg,
                uint8_t *stack, unsigned bytes, uint8_t priority, unsigned slice)
{
    object_init(&t->object, THREAD, name);
    return thread_setup(t, entry, arg, stack, bytes, priority, slice);
}

Thread *thread_self(void) { return CURRENT; }

Thread *thread_new(const char *name, Callback entry, void *arg,
                   unsigned bytes, uint8_t priority, unsigned slice)
{
    Thread *t = (Thread *)object_new(THREAD, name);
    if (t) {
        uint8_t *stack = allocate(bytes);
        if (!stack) {
            object_delete(&t->object);
            return NULL;
        }
        thread_setup(t, entry, arg, stack, bytes, priority, slice);
    }
    return t;
}

int thread_delete(Thread *t)
{
    if (t->state & STATE)
        ready_remove(t);
    timer_detach(&t->timer);
    t->state = CLOSED;
    uint32_t key = irq_save();
    insert_after(DEAD_LIST, &t->queue);
    irq_restore(key);
    return 0;
}

int thread_yield(void)
{
    uint32_t key = irq_save();
    Thread *t = CURRENT;
    int rotate = (t->state & STATE) == READY && t->queue.next != t->queue.prev;
    if (rotate) {
        unlink_node(&t->queue);
        insert_after(READY_LIST[t->priority].prev, &t->queue);
    }
    irq_restore(key);
    if (rotate)
        schedule();
    return 0;
}

int thread_suspend(Thread *t)
{
    if ((t->state & STATE) != READY)
        return -1;
    uint32_t key = irq_save();
    t->state = (t->state & ~STATE) | WAIT;
    ready_remove(t);
    timer_stop(&t->timer);
    irq_restore(key);
    hook(THREAD_SUSPEND_HOOK, t);
    return 0;
}

int thread_sleep(uint32_t ticks)
{
    uint32_t key = irq_save();
    Thread *t = CURRENT;
    thread_suspend(t);
    timer_control(&t->timer, 0, &ticks);
    timer_start(&t->timer);
    irq_restore(key);
    schedule();
    if (t->error == TIMEOUT)
        t->error = 0;
    return 0;
}

int thread_delay(uint32_t ticks) { return thread_sleep(ticks); }
int thread_mdelay(int32_t ms) { return thread_sleep(ms_ticks(ms)); }

int thread_resume(Thread *t)
{
    if ((t->state & STATE) != WAIT)
        return -1;
    uint32_t key = irq_save();
    unlink_node(&t->queue);
    timer_stop(&t->timer);
    irq_restore(key);
    ready_add(t);
    hook(THREAD_RESUME_HOOK, t);
    return 0;
}

int thread_start(Thread *t)
{
    t->priority = t->initial_priority;
    t->mask = 1u << t->priority;
    t->state = WAIT;
    thread_resume(t);
    if (CURRENT)
        schedule();
    return 0;
}

int thread_control(Thread *t, int op, const uint8_t *priority)
{
    if (op == 0)
        return thread_start(t);
    if (op == 1)
        return thread_delete(t);
    if (op == 2) {
        uint32_t key = irq_save();
        int ready = (t->state & STATE) == READY;
        if (ready)
            ready_remove(t);
        t->priority = *priority;
        t->mask = 1u << t->priority;
        if (ready)
            ready_add(t);
        irq_restore(key);
    }
    return 0;
}

void idle_cleanup(void)
{
    while (DEAD_LIST->next != DEAD_LIST) {
        uint32_t key = irq_save();
        if (DEAD_LIST->next == DEAD_LIST) {
            irq_restore(key);
            return;
        }
        Thread *t = MEMBER(DEAD_LIST->next, Thread, queue);
        unlink_node(&t->queue);
        lock_scheduler();
        hook(t->cleanup, t);
        unsigned fixed = is_static(&t->object);
        unlock_scheduler();
        irq_restore(key);
        if (fixed)
            return;
        release(t->stack);
        object_delete(&t->object);
    }
}

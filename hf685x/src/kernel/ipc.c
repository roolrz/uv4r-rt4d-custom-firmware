#include "kernel.h"

int wake_all(Link *head)
{
    while (head->next != head) {
        uint32_t key = irq_save();
        Thread *t = MEMBER(head->next, Thread, queue);
        t->error = -1;
        thread_resume(t);
        irq_restore(key);
    }
    return 0;
}

int wait_enqueue(Link *head, Thread *t, unsigned order)
{
    thread_suspend(t);
    Link *p = head;
    if (order == BY_PRIORITY) {
        p = head->next;
        while (p != head && MEMBER(p, Thread, queue)->priority <= t->priority)
            p = p->next;
    } else if (order != FIFO) {
        return 0;
    }
    insert_after(p->prev, &t->queue);
    return 0;
}

static int block(Link *head, Thread *t, unsigned order, int32_t timeout, uint32_t key)
{
    wait_enqueue(head, t, order);
    if (timeout > 0) {
        uint32_t ticks = timeout;
        timer_control(&t->timer, 0, &ticks);
        timer_start(&t->timer);
    }
    irq_restore(key);
    schedule();
    return t->error;
}

static void sem_setup(Semaphore *s, unsigned count, uint8_t order)
{
    reset_link(&s->waiting);
    s->count = count;
    s->object.flags = order;
}

int sem_init(Semaphore *s, const char *name, unsigned count, uint8_t order)
{
    object_init(&s->object, SEMAPHORE, name);
    sem_setup(s, count, order);
    return 0;
}

Semaphore *sem_new(const char *name, unsigned count, uint8_t order)
{
    Semaphore *s = (Semaphore *)object_new(SEMAPHORE, name);
    if (s)
        sem_setup(s, count, order);
    return s;
}

int sem_take(Semaphore *s, int32_t timeout)
{
    hook(BEFORE_TAKE, s);
    uint32_t key = irq_save();
    if (s->count) {
        s->count--;
        irq_restore(key);
    } else if (!timeout) {
        irq_restore(key);
        return TIMEOUT;
    } else {
        Thread *t = CURRENT;
        t->error = 0;
        int result = block(&s->waiting, t, s->object.flags, timeout, key);
        if (result)
            return result;
    }
    hook(AFTER_TAKE, s);
    return 0;
}

int sem_give(Semaphore *s)
{
    hook(BEFORE_GIVE, s);
    uint32_t key = irq_save();
    int waiting = s->waiting.next != &s->waiting;
    if (waiting)
        thread_resume(MEMBER(s->waiting.next, Thread, queue));
    else
        s->count++;
    irq_restore(key);
    if (waiting)
        schedule();
    return 0;
}

static void mutex_setup(Mutex *m, uint8_t order)
{
    reset_link(&m->waiting);
    m->available = 1;
    m->saved_priority = UINT8_MAX;
    m->depth = 0;
    m->owner = NULL;
    m->object.flags = order;
}

int mutex_init(Mutex *m, const char *name, uint8_t order)
{
    object_init(&m->object, MUTEX, name);
    mutex_setup(m, order);
    return 0;
}

Mutex *mutex_new(const char *name, uint8_t order)
{
    Mutex *m = (Mutex *)object_new(MUTEX, name);
    if (m)
        mutex_setup(m, order);
    return m;
}

int mutex_delete(Mutex *m)
{
    wake_all(&m->waiting);
    object_delete(&m->object);
    return 0;
}

int mutex_take(Mutex *m, int32_t timeout)
{
    Thread *t = CURRENT;
    uint32_t key = irq_save();
    hook(BEFORE_TAKE, m);
    t->error = 0;
    if (m->owner == t) {
        m->depth++;
    } else {
        while (!m->available) {
            if (!timeout) {
                t->error = TIMEOUT;
                irq_restore(key);
                return TIMEOUT;
            }
            if (t->priority < m->owner->priority)
                thread_control(m->owner, 2, &t->priority);
            int result = block(&m->waiting, t, m->object.flags, timeout, key);
            if (result == -9)  /* Retry branch at 0x9eed8. */
                continue;
            if (result)
                return result;
            key = irq_save();
            goto acquired;
        }
        m->available--;
        m->owner = t;
        m->saved_priority = t->priority;
        m->depth++;
    }
acquired:
    irq_restore(key);
    hook(AFTER_TAKE, m);
    return 0;
}

int mutex_give(Mutex *m)
{
    Thread *t = CURRENT;
    uint32_t key = irq_save();
    hook(BEFORE_GIVE, m);
    if (m->owner != t) {
        t->error = -1;
        irq_restore(key);
        return -1;
    }
    int handoff = 0;
    if (!--m->depth) {
        if (m->saved_priority != t->priority)
            thread_control(t, 2, &m->saved_priority);
        if (m->waiting.next != &m->waiting) {
            Thread *next = MEMBER(m->waiting.next, Thread, queue);
            m->owner = next;
            m->saved_priority = next->priority;
            m->depth++;
            thread_resume(next);
            handoff = 1;
        } else {
            m->available++;
            m->saved_priority = UINT8_MAX;
            m->owner = NULL;
        }
    }
    irq_restore(key);
    if (handoff)
        schedule();
    return 0;
}

int event_init(Event *event, const char *name, uint8_t order)
{
    object_init(&event->object, EVENT, name);
    reset_link(&event->waiting);
    event->object.flags = order;
    event->bits = 0;
    return 0;
}

static uint32_t match_bits(Event *event, uint32_t mask, uint8_t flags)
{
    uint32_t found = event->bits & mask;
    if (flags & ALL_BITS)
        return found == mask ? found : 0;
    return flags & ANY_BIT ? found : 0;
}

int event_send(Event *event, uint32_t bits)
{
    if (!bits) return -1;
    uint32_t key = irq_save();
    event->bits |= bits;
    hook(BEFORE_GIVE,event);
    int woke = 0;
    Link *head = &event->waiting;
    for (Link *p = head->next; p != head;) {
        Thread *t = MEMBER(p,Thread,queue);
        p = p->next;
        uint32_t found = match_bits(event,t->event_mask,t->event_flags);
        if (!found) continue;
        t->event_mask = found;
        if (t->event_flags & CLEAR_BITS) event->bits &= ~found;
        thread_resume(t);
        woke = 1;
    }
    irq_restore(key);
    if (woke) schedule();
    return 0;
}

int event_wait(Event *event, uint32_t mask, uint8_t flags, int32_t timeout, uint32_t *out)
{
    if (!mask) return -1;
    Thread *t = CURRENT;
    t->error = 0;
    hook(BEFORE_TAKE,event);
    uint32_t key = irq_save();
    uint32_t found = match_bits(event,mask,flags);
    if (found) {
        if (out) *out = found;
        if (flags & CLEAR_BITS) event->bits &= ~found;
    } else if (!timeout) {
        t->error = TIMEOUT;
    } else {
        t->event_mask = mask;
        t->event_flags = flags;
        int result = block(&event->waiting,t,event->object.flags,timeout,key);
        if (result) return result;
        key = irq_save();
        if (out) *out = t->event_mask;
    }
    irq_restore(key);
    hook(AFTER_TAKE,event);
    return t->error;
}

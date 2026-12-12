#include "kernel.h"

#define SWITCH_HOOK_ADDRESS    0x420d84
#define STACK_INVALID_TEXT     0x15abf1
#define STACK_LOW_TEXT         0x15ac0b

typedef void (*SwitchHook)(Thread *, Thread *);

void scheduler_init(void)
{
    LOCK_DEPTH = 0;
    for (int i = 0; i < PRIORITIES; i++)
        reset_link(&READY_LIST[i]);
    RUN_PRIORITY = PRIORITIES - 1;
    CURRENT = NULL;
    READY_MASK = 0;
    reset_link(DEAD_LIST);
}

void scheduler_start(void)
{
    unsigned p = first_set(READY_MASK) - 1;
    Thread *next = MEMBER(READY_LIST[p].next, Thread, queue);
    CURRENT = next;
    first_context(&next->sp);
}

void schedule(void)
{
    uint32_t key = irq_save();
    if (LOCK_DEPTH == 0) {
        unsigned p = first_set(READY_MASK) - 1;
        Thread *next = MEMBER(READY_LIST[p].next, Thread, queue);
        Thread *old = CURRENT;
        if (old != next) {
            CURRENT = next;
            RUN_PRIORITY = p;
            SwitchHook observer = RAM(SwitchHook, SWITCH_HOOK_ADDRESS);
            if (observer)
                observer(old, next);
            uint8_t *sp = next->sp;
            if (next->stack[0] != '#' || sp <= next->stack || sp > next->stack + next->bytes) {
                log_text((const char *)STACK_INVALID_TEXT, next);
                uint32_t saved = irq_save();
                while (saved) {}
            } else if (sp <= next->stack + 32) {
                log_text((const char *)STACK_LOW_TEXT, next);
            }
            if (IRQ_DEPTH)
                defer_context(&old->sp, &next->sp);
            else
                context_switch(&old->sp, &next->sp);
        }
    }
    irq_restore(key);
}

void ready_add(Thread *t)
{
    uint32_t key = irq_save();
    t->state = (t->state & ~STATE) | READY;
    insert_after(READY_LIST[t->priority].prev, &t->queue);
    READY_MASK |= t->mask;
    irq_restore(key);
}

void ready_remove(Thread *t)
{
    uint32_t key = irq_save();
    unlink_node(&t->queue);
    Link *head = &READY_LIST[t->priority];
    if (head->next == head)
        READY_MASK &= ~t->mask;
    irq_restore(key);
}

void lock_scheduler(void)
{
    uint32_t key = irq_save();
    LOCK_DEPTH++;
    irq_restore(key);
}

void unlock_scheduler(void)
{
    uint32_t key = irq_save();
    int16_t n = LOCK_DEPTH - 1;
    LOCK_DEPTH = n;
    if (n <= 0)
        LOCK_DEPTH = 0;
    irq_restore(key);
    if (n <= 0)
        schedule();
}

#include "kernel.h"
extern void *copy_bytes(void *, const void *, unsigned);

int mq_init(MessageQueue *q, const char *name, void *storage,
            unsigned width, unsigned bytes, uint8_t order)
{
    object_init(&q->object, 5, name);
    q->object.flags = order;
    reset_link(&q->waiting);
    q->width = (width + 3) & (UINT16_MAX & ~3u);
    q->storage = storage;
    unsigned stride = sizeof(Node *) + q->width;
    q->capacity = bytes / stride;
    q->first = q->last = q->available = NULL;
    for (unsigned i = 0; i < q->capacity; i++) {
        Node *node = (Node *)((uint8_t *)storage + i * stride);
        node->next = q->available;
        q->available = node;
    }
    q->count = 0;
    return 0;
}

int mq_send(MessageQueue *q, const void *data, unsigned bytes)
{
    if (bytes > q->width)
        return -1;
    hook(BEFORE_GIVE, q);
    uint32_t key = irq_save();
    Node *node = q->available;
    if (!node) {
        irq_restore(key);
        return -3;
    }
    q->available = node->next;
    irq_restore(key);

    node->next = NULL;
    copy_bytes(node->data, data, bytes);

    key = irq_save();
    if (q->last)
        q->last->next = node;
    q->last = node;
    if (!q->first)
        q->first = node;
    q->count++;
    int wake = q->waiting.next != &q->waiting;
    if (wake)
        thread_resume(MEMBER(q->waiting.next, Thread, queue));
    irq_restore(key);
    if (wake)
        schedule();
    return 0;
}

int mq_recv(MessageQueue *q, void *out, unsigned bytes, int32_t timeout)
{
    Thread *self = CURRENT;
    hook(BEFORE_TAKE, q);
    uint32_t key = irq_save();
    if (!q->count && !timeout) {
        irq_restore(key);
        return TIMEOUT;
    }
    while (!q->count) {
        self->error = 0;
        if (!timeout) {
            irq_restore(key);
            self->error = TIMEOUT;
            return TIMEOUT;
        }
        wait_enqueue(&q->waiting, self, q->object.flags);
        uint32_t start = 0;
        if (timeout > 0) {
            uint32_t delay = timeout;
            start = get_ticks();
            timer_control(&self->timer, 0, &delay);
            timer_start(&self->timer);
        }
        irq_restore(key);
        schedule();
        if (self->error)
            return self->error;
        key = irq_save();
        if (timeout > 0) {
            int32_t left = (uint32_t)timeout - (get_ticks() - start);
            timeout = left < 0 ? 0 : left;
        }
    }
    Node *node = q->first;
    q->first = node->next;
    q->count--;
    if (q->last == node)
        q->last = NULL;
    irq_restore(key);

    /* Node length is fixed. A short send does not clear the remaining bytes. */
    copy_bytes(out, node->data, bytes > q->width ? q->width : bytes);
    key = irq_save();
    node->next = q->available;
    q->available = node;
    irq_restore(key);
    hook(AFTER_TAKE, q);
    return 0;
}

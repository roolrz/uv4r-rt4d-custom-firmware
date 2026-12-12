#include "ring.h"

extern void frame_copy(void *, const void *, unsigned);

/* The low bit toggles on wrap. Equal positions indicate a full buffer
 * exactly when the two wrap bits differ. */
unsigned ring_used(const Ring *q)
{
    int delta = (q->write >> 1) - (q->read >> 1);
    if (!delta) return q->read == q->write ? 0 : q->capacity;
    return delta < 0 ? q->capacity + delta : delta;
}

static uint16_t advance(uint16_t cursor, unsigned n, unsigned capacity)
{
    unsigned pos = (cursor >> 1) + n;
    if (pos >= capacity) {
        pos -= capacity;
        cursor ^= 1;
    }
    return (pos << 1) | (cursor & 1);
}

static void append(Ring *q, const uint8_t *src, unsigned n)
{
    unsigned pos = q->write >> 1;
    unsigned span = q->capacity - pos;
    frame_copy(q->bytes + pos, src, n < span ? n : span);
    if (n >= span) frame_copy(q->bytes, src + span, n - span);
    q->write = advance(q->write,n,q->capacity);
}

unsigned ring_put(Ring *q, const uint8_t *src, unsigned n)
{
    unsigned free = q->capacity - ring_used(q);
    if (!free) return 0;
    if (n > free) n = free;
    append(q,src,n);
    return n;
}

unsigned ring_force(Ring *q, const uint8_t *src, unsigned n)
{
    unsigned capacity = q->capacity;
    unsigned free = capacity - ring_used(q);
    if (n > capacity) {
        src += n - capacity;
        n = capacity;
    }
    unsigned wrap = (q->write >> 1) + n >= capacity;
    append(q,src,n);
    /* Preserve the firmware's read mirror transition even when a forced
     * write wraps past the end without the old read pointer wrapping. */
    if (n > free)
        q->read = (q->write & ~1u) | ((q->read ^ wrap) & 1);
    return n;
}

unsigned ring_take(Ring *q, uint8_t *dst, unsigned n)
{
    unsigned used = ring_used(q);
    if (!used) return 0;
    if (n > used) n = used;
    unsigned pos = q->read >> 1;
    unsigned span = q->capacity - pos;
    frame_copy(dst, q->bytes + pos, n < span ? n : span);
    if (n >= span) frame_copy(dst + span, q->bytes, n - span);
    q->read = advance(q->read,n,q->capacity);
    return n;
}

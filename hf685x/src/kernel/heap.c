#include "kernel.h"

extern void heap_error(int);
extern void *copy_bytes(void *, const void *, unsigned);
enum { HEAP = 6, FREE_TAG = 0x1ea01ea0, USED = 1, MIN_PAYLOAD = 12 };

static unsigned aligned(unsigned bytes)
{
    bytes = (bytes + 3) & ~3u;
    return bytes < MIN_PAYLOAD ? MIN_PAYLOAD : bytes;
}

static unsigned capacity(Block *b)
{
    return (uintptr_t)b->next - (uintptr_t)b - sizeof(Block);
}

static void push_free(Heap *h, Block *b)
{
    Block *head = h->free_head;
    b->free_next = head->free_next;
    b->free_prev = head;
    head->free_next->free_prev = b;
    head->free_next = b;
}

static void pop_free(Block *b)
{
    b->free_next->free_prev = b->free_prev;
    b->free_prev->free_next = b->free_next;
}

static Block *split(Block *b, unsigned bytes)
{
    Block *tail = (Block *)((uintptr_t)(b + 1) + bytes);
    tail->tag = FREE_TAG;
    tail->heap = b->heap;
    tail->next = b->next;
    tail->prev = b;
    b->next->prev = tail;
    b->next = tail;
    return tail;
}

static void merge_next(Block *b)
{
    Block *next = b->next;
    b->next = next->next;
    b->next->prev = b;
    pop_free(next);
}

static int acquire(Heap *h)
{
    int result = sem_take(&h->lock, -1);
    if (result)
        heap_error(result);
    return !result;
}

static void update_peak(Heap *h)
{
    unsigned used = h->size - h->available;
    if (h->peak < used)
        h->peak = used;
}

int heap_init(Heap *h, const char *name, void *base, unsigned bytes)
{
    object_init(&h->object, HEAP, name);
    h->base = base;
    h->size = bytes & ~3u;
    h->peak = 2 * sizeof(Block);
    h->available = h->size - h->peak;
    h->free_head = &h->sentinel;
    h->sentinel = (Block){FREE_TAG, h, NULL, NULL, h->free_head, h->free_head};
    Block *first = h->first = base;
    Block *end = (Block *)((uintptr_t)base + h->size - sizeof(Block));
    *first = (Block){FREE_TAG, h, end, end, NULL, NULL};
    *end = (Block){FREE_TAG | USED, h, first, first, NULL, NULL};
    push_free(h, first);
    sem_init(&h->lock, name, 1, FIFO);
    return 0;
}

void *heap_alloc(Heap *h, unsigned bytes)
{
    unsigned size = aligned(bytes);
    if (size >= h->available || !acquire(h))
        return NULL;
    Block *b = h->free_head->free_next;
    while (b != h->free_head && capacity(b) < size)
        b = b->free_next;
    if (b == h->free_head) {
        sem_give(&h->lock);
        return NULL;
    }
    unsigned room = capacity(b);
    pop_free(b);
    b->free_next = b->free_prev = NULL;
    if (room >= size + sizeof(Block) + MIN_PAYLOAD) {
        push_free(h, split(b, size));
        h->available -= sizeof(Block) + size;
    } else {
        h->available -= room;
    }
    update_peak(h);
    b->tag |= USED;
    sem_give(&h->lock);
    return b + 1;
}

void heap_free(void *ptr)
{
    if (!ptr)
        return;
    Block *b = (Block *)ptr - 1;
    Heap *h = b->heap;
    if (!acquire(h))
        return;
    b->tag &= ~USED;
    h->available += capacity(b);
    int insert = b->prev->tag & USED;
    if (!insert) {
        h->available += sizeof(Block);
        b->prev->next = b->next;
        b->next->prev = b->prev;
        b = b->prev;
    }
    if (!(b->next->tag & USED)) {
        h->available += sizeof(Block);
        merge_next(b);
    }
    if (insert)
        push_free(h, b);
    sem_give(&h->lock);
}

void *heap_resize(Heap *h, void *ptr, unsigned bytes)
{
    if (!bytes) {
        heap_free(ptr);
        return NULL;
    }
    unsigned size = aligned(bytes);
    if (!ptr)
        return heap_alloc(h, size);
    Block *b = (Block *)ptr - 1;
    unsigned old = capacity(b);
    if (old >= size && old <= size + sizeof(Block) + MIN_PAYLOAD)
        return ptr;
    if (!acquire(h))
        return NULL;
    if (old < size) {
        if ((b->next->tag & USED) || old + capacity(b->next) <= size + MIN_PAYLOAD) {
            sem_give(&h->lock);
            void *moved = heap_alloc(h, size);
            if (moved) {
                copy_bytes(moved, ptr, old);
                heap_free(ptr);
            }
            return moved;
        }
        h->available -= size - old;
        update_peak(h);
        merge_next(b);
        push_free(h, split(b, size));
    } else {
        Block *tail = split(b, size);
        if (!(tail->next->tag & USED)) {
            h->available -= capacity(tail->next);
            merge_next(tail);
        }
        push_free(h, tail);
        h->available += capacity(tail);
    }
    sem_give(&h->lock);
    return ptr;
}

void *allocate(uint32_t bytes)
{
    void *ptr = heap_alloc(PRIMARY_HEAP, bytes);
    return ptr ? ptr : heap_alloc(FALLBACK_HEAP, bytes);
}

void release(void *ptr) { heap_free(ptr); }

/* General-purpose allocation has a different search order from allocate(),
 * which is used by the object and thread constructors. */
int system_heap_init(void *begin, void *end)
{
    return heap_init(SYSTEM_HEAP, "heap", begin, (uintptr_t)end - (uintptr_t)begin);
}

void *system_alloc(unsigned bytes)
{
    void *ptr = heap_alloc(SYSTEM_HEAP, bytes);
    if (ptr)
        return ptr;
    Link *head = &class_lookup(HEAP)->objects;
    for (Link *p = head->next; p != head; p = p->next) {
        Heap *heap = MEMBER(p, Heap, object.objects);
        if (heap != SYSTEM_HEAP) {
            ptr = heap_alloc(heap, bytes);
            if (ptr)
                return ptr;
        }
    }
    return NULL;
}

void system_free(void *ptr) { heap_free(ptr); }

void *system_resize(void *ptr, unsigned bytes)
{
    if (!ptr)
        return system_alloc(bytes);
    if (!bytes) {
        heap_free(ptr);
        return NULL;
    }
    Block *b = (Block *)ptr - 1;
    void *resized = heap_resize(b->heap, ptr, bytes);
    if (resized)
        return resized;
    resized = system_alloc(bytes);
    if (resized) {
        unsigned old = capacity(b);
        copy_bytes(resized, ptr, old < bytes ? old : bytes);
        heap_free(ptr);
    }
    return resized;
}

void *system_calloc(unsigned count, unsigned width)
{
    unsigned bytes = count * width;
    void *ptr = system_alloc(bytes);
    if (ptr)
        fill_bytes(ptr, 0, bytes);
    return ptr;
}

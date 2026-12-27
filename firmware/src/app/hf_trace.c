#include "hf_trace.h"
#include "FreeRTOS.h"
#include "task.h"

#include <string.h>

/* Pack variable-length frames so a full boot and channel setup fit easily.
 * Only the highest-priority radio task writes. Readers mask preemption
 * during the copy, never while formatting or sending serial output. */
enum { CAPACITY = 2048 };

typedef struct {
    uint32_t ms;
    uint16_t size;
    bool outgoing;
} Header;

static uint8_t ring[CAPACITY];
static uint32_t head, tail, losses;

static size_t contiguous(uint32_t cursor, size_t size)
{
    size_t left = CAPACITY - cursor % CAPACITY;
    return size < left ? size : left;
}

static void append(const void *data, size_t size)
{
    size_t first = contiguous(head, size);
    memcpy(ring + head % CAPACITY, data, first);
    memcpy(ring, (const uint8_t *)data + first, size - first);
    head += size;
}

static void take(void *data, size_t size)
{
    size_t first = contiguous(tail, size);
    memcpy(data, ring + tail % CAPACITY, first);
    memcpy((uint8_t *)data + first, ring, size - first);
    tail += size;
}

void hf_trace_record(bool outgoing, const uint8_t *frame, size_t size)
{
    configASSERT(size <= HF6853_FRAME_OVERHEAD + HF6853_MAX_PAYLOAD);
    Header header = {.ms = xTaskGetTickCount(), .size = size, .outgoing = outgoing};
    while (head - tail + sizeof header + size > CAPACITY) {
        Header oldest;
        take(&oldest, sizeof oldest);
        tail += oldest.size;
        ++losses;
    }
    append(&header, sizeof header);
    append(frame, size);
}

bool hf_trace_read(HfTraceFrame *frame)
{
    taskENTER_CRITICAL();
    bool available = tail != head;
    if (available) {
        Header header;
        take(&header, sizeof header);
        frame->ms = header.ms;
        frame->size = header.size;
        frame->outgoing = header.outgoing;
        take(frame->bytes, header.size);
    }
    taskEXIT_CRITICAL();
    return available;
}

void hf_trace_clear(void)
{
    taskENTER_CRITICAL();
    tail = head;
    losses = 0;
    taskEXIT_CRITICAL();
}

uint32_t hf_trace_losses(void)
{
    taskENTER_CRITICAL();
    uint32_t count = losses;
    taskEXIT_CRITICAL();
    return count;
}

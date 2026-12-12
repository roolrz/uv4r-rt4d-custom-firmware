/* FM100B frame input, QEMU bindings. Each half holds three DMA-sized blocks. */
#include "rx_map.h"
#include "receive.h"

enum { STRIDE = 2, CHUNK = BLOCK * STRIDE, HALF = 3 * CHUNK, CAPTURE_CHUNKS = 2 * HALF / CHUNK };
typedef struct {
    uint32_t unknown[2], chunks, processed_at;
} Capture;
#define REG(type, address) (*(type volatile *)(address))
#define CAPTURE REG(Capture *, RX_CAPTURE_PTR)
#define SAMPLES REG(int16_t *, RX_SAMPLES_PTR)
#define READING REG(uint8_t, RX_READING_HALF)
#define READY_HALF REG(uint8_t, RX_READY_HALF)
#define LAST REG(uint32_t, RX_LAST_TICK)
#define STAMPS ((volatile uint32_t *)RX_TIMESTAMPS)
#define SIGNAL ((void *)RX_SEMAPHORE)
extern uint32_t irq_save(void);
extern void irq_restore(uint32_t);
extern uint32_t get_ticks(void);
extern void sem_give(void *);
extern void sem_take(void *, int);
extern void *frame_alloc(unsigned);
extern void frame_log(const char *);
extern void frame_copy(void *, const void *, unsigned);
extern void frame_ready(void);
extern void rx_filter(const int16_t *);

void frame_push(const int16_t *src)
{
    unsigned slot = CAPTURE->chunks % CAPTURE_CHUNKS;
    /* Only the first chunk of a half checks ownership. A skipped copy
       still advances the counter. Preserve the original timing. */
    if (!((slot == 0 && READING == 1) || (slot == 3 && READING == 2)))
        frame_copy(SAMPLES + CHUNK * slot, src, CHUNK * sizeof(*src));
    CAPTURE->chunks++;
    if (slot == 2 || slot == 5) {
        unsigned half = slot == 5;
        STAMPS[half] = get_ticks();
        READY_HALF = half + 1;
        sem_give(SIGNAL);
    }
}

int frame_take(int16_t *dst, uint32_t *stamp)
{
    unsigned ready = READY_HALF;
    if (!ready)
        return -1;
    unsigned half = ready != 1;
    uint32_t ticks = STAMPS[half];
    if (ticks == LAST)
        return -1;
    uint32_t key = irq_save();
    READING = ready;
    LAST = ticks;
    frame_copy(dst, SAMPLES + HALF * half, HALF * sizeof(*dst));
    *stamp = STAMPS[half];
    READING = 0;
    irq_restore(key);
    return 0;
}

#ifdef FM100_RX_OBSERVER
extern void observe_rx(const int16_t *samples);
void compact_samples(int16_t *p)
#else
static void compact_samples(int16_t *p)
#endif
{
    for (unsigned i = 0; i < BLOCK; i++)
        p[i] = p[STRIDE * i];
#ifdef FM100_RX_OBSERVER
    observe_rx(p);
#endif
    rx_filter(p);
}

void frame_rx_task(void)
{
    int16_t *buf = frame_alloc(2 * HALF * sizeof(*buf));
    if (!buf) {
        frame_log((const char *)RX_ALLOC_ERROR_TEXT);
        return;
    }
    for (;;) {
        sem_take(SIGNAL, -1);
        int mode = REG(int16_t, RX_MODE);
        if (mode == 0 || mode == 2 || mode == 5 || REG(uint16_t, RX_ENABLE) != 1)
            continue;
        if (frame_take(buf, &CAPTURE->processed_at))
            continue;
        for (int16_t *p = buf; p < buf + HALF; p += CHUNK)
            compact_samples(p);
        int pos = REG(int16_t, RX_WRITE_CURSOR);
        if (pos % BLOCK) {
            REG(int16_t, RX_WRITE_CURSOR) = 0;
            REG(int16_t, RX_READ_CURSOR) = 0;
        } else {
            REG(int16_t, RX_READY_CURSOR) = pos;
            frame_ready();
        }
    }
}

extern void slot_one(void);
extern void slot_five_prepare(void);
extern void slot_five(void);

void frame_ready(void)
{
    unsigned slot = (REG(uint16_t, RX_SLOT_INDEX) + 1) & 1;
    REG(uint16_t, RX_SLOT_INDEX) = slot;
    int action = ((volatile int16_t *)RX_SLOT_ACTIONS)[slot];
    if (action == 1)
        slot_one();
    else if (action == 5) {
        if (REG(int16_t, RX_MODE) != 4)
            slot_five_prepare();
        slot_five();
    }
}

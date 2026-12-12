#include "kernel.h"

#define BOARD_INIT_BEGIN       0xb8da8
#define APP_INIT_BEGIN         0xb8db0
#define APP_INIT_END           0xb8e0c
#define IDLE_HOOK_ADDRESS      0x420ae0
#define IDLE_THREAD_ADDRESS    0x420a60
#define IDLE_STACK_ADDRESS     0x420ae4
#define CPSR_SUPERVISOR        0x13
#define CPSR_THUMB             (1u << 5)
#define STACK_FILL_WORD        0xdeadbeef

unsigned first_set(uint32_t bits)
{
    return bits ? 1u + __builtin_ctz(bits) : 0;
}

void *make_stack(Callback entry, void *arg, uint8_t *last, void (*finish)(void))
{
    uint32_t *top = (uint32_t *)(((uintptr_t)last + 4) & ~7u);
    uint32_t *frame = top - 16;
    frame[0] = ((uintptr_t)entry & 1) ? (CPSR_SUPERVISOR | CPSR_THUMB) : CPSR_SUPERVISOR;
    frame[1] = (uintptr_t)arg;
    for (unsigned i = 2; i < 14; i++)
        frame[i] = STACK_FILL_WORD;
    frame[14] = (uintptr_t)finish;
    frame[15] = (uintptr_t)entry;
    return frame;
}

uint32_t get_ticks(void) { return TICKS; }

void set_ticks(uint32_t value)
{
    uint32_t key = irq_save();
    TICKS = value;
    irq_restore(key);
    tick_changed();
}

void tick(void)
{
    TICKS++;
    Thread *t = CURRENT;
    if (!--t->ticks_left) {
        t->ticks_left = t->quantum;
        thread_yield();
    }
    timer_check();
}

uint32_t ms_ticks(int32_t ms)
{
    if (ms < 0)
        return UINT32_MAX;
    return (int32_t)(ms * 1000u + 999u) / 1000;
}

typedef int (*Init)(void);
static void components(uintptr_t first, uintptr_t end)
{
    for (; first < end; first += sizeof(Init))
        RAM(Init, first)();
}

void board_components(void) { components(BOARD_INIT_BEGIN, APP_INIT_BEGIN); }
void app_components(void) { components(APP_INIT_BEGIN, APP_INIT_END); }

void main_entry(void *unused)
{
    (void)unused;
    app_components();
    application();
}

int main_init(void)
{
    return thread_start(thread_new("main", main_entry, NULL, 4096, 10, 20));
}

void idle_entry(void *unused)
{
    (void)unused;
    typedef void (*IdleHook)(void);
    for (;;) {
        IdleHook fn = RAM(IdleHook, IDLE_HOOK_ADDRESS);
        if (fn)
            fn();
        idle_cleanup();
        idle_wait();
    }
}

void idle_init(void)
{
    Thread *idle = (Thread *)IDLE_THREAD_ADDRESS;
    thread_init(idle, "tidle", idle_entry, NULL, (uint8_t *)IDLE_STACK_ADDRESS, 512, 31, 32);
    thread_start(idle);
}

int system_entry(void)
{
    irq_save();
    board_start();
    timer_system_init();
    scheduler_init();
    main_init();
    timer_worker_init();
    idle_init();
    scheduler_start();
    return 0;
}

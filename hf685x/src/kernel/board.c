#include "kernel.h"

#define SYS_HEAP_START         0x900000
#define SYS_HEAP_END           0x940000
#define TCM_HEAP_START         0x438838
#define TCM_HEAP_END           0x440000
#define BOARD_START_TEXT       0x15a250

extern void init_9732c(void), init_9c034(void), init_9bdd4(void), init_97aec(void);
extern void console_select(const char *);
extern void enable_alignment(void);
extern void board_components(void);

int alignment_init(void)
{
    enable_alignment();
    return 0;
}

void board_start(void)
{
    system_heap_init((void *)SYS_HEAP_START, (void *)SYS_HEAP_END);
    log_text((const char *)BOARD_START_TEXT);
    heap_init(PRIMARY_HEAP, "TCM", (void *)TCM_HEAP_START, TCM_HEAP_END - TCM_HEAP_START);
    init_9732c();
    init_9c034();
    init_9bdd4();
    init_97aec();
    console_select("uart2");
    board_components();
}

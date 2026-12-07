#include "dumper.h"

#include <stdio.h>
#include <stdlib.h>

void board_init(DumpInfo *info)
{
    *info = (DumpInfo){262144, 1048576, 20480, 512, 0xef4014, {1, 2, 3}};
}

int uart_get(void)
{
    int value = getchar();
    if (value == EOF) {
        exit(0);
    }
    return value;
}

int uart_put(const void *data, size_t size)
{
    return fwrite(data, 1, size, stdout) == size ? fflush(stdout) : -1;
}

void led_progress(void) {}

int board_read(uint8_t region, uint32_t offset, uint8_t *data, size_t size)
{
    if (region == BOOT_ROM && getenv("DUMPER_TEST_ROM_FAULT")) {
        return -1;
    }
    while (size--) {
        *data++ = (uint8_t)(region + offset++);
    }
    return 0;
}

#ifndef DMUV4R_DUMPER_H
#define DMUV4R_DUMPER_H

#include <stddef.h>
#include <stdint.h>

enum { INFO, MAIN_FLASH, SPI_NOR, BOOT_ROM, USER_DATA, REGION_COUNT };
enum { MAX_BLOCK = 1024 };

typedef struct {
    uint32_t main_size;
    uint32_t nor_size;
    uint32_t boot_size;
    uint32_t user_size;
    uint32_t jedec_id;
    uint32_t uid[3];
} DumpInfo;

void board_init(DumpInfo *info);
int uart_get(void);
int uart_put(const void *data, size_t size);
void led_progress(void);
int board_read(uint8_t region, uint32_t offset, uint8_t *data, size_t size);

#endif

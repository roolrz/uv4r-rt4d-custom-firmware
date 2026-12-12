#ifndef FM100_COMMANDS_H
#define FM100_COMMANDS_H
#include <stdint.h>
typedef struct {
    uint8_t started, option, busy;
} CommandFlags;
typedef void (*CommandCall)(uintptr_t target, uintptr_t first, uintptr_t second);
void dispatch_standard(uint8_t *packet, CommandFlags *flags, CommandCall call);
#endif

#include "machine.h"
#include <stdio.h>
static uint8_t memory[0x16d7c8];

int main(void)
{
    Cpu cpu = {.memory = memory, .size = sizeof memory};
    load_constants(&cpu);
    if (cpu.stop) return 1;
    return fwrite(memory+0x10000, 1, sizeof memory-0x10000, stdout) != sizeof memory-0x10000;
}

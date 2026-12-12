/* Run strict and synthetic reset probes with fresh memory each time. */
#include "machine.h"
#include <stdio.h>
#include <string.h>

static U reads, mode, mmio_count, queries;
static uint8_t registers[0x100000];
static int replay(U site, U addr, unsigned width, int write, U *value)
{
    if (mode == 5 && site == 0x8e418 && addr == 0x803008 && !write && width == 4) {
        *value = 0xffffffff;
        return 1;
    }
    if (mode >= 3 && site == 0x97d04 && addr == 0xc0000120 && width == 4 && !write) {
        *value = reads++;
        return 1;
    }
    if (addr < 0x800000 || (Wide)addr+width > 0x900000 ||
        (mode == 1 && addr >= 0x803000 && addr < 0x804000) ||
        (mode == 4 && site == 0x8e3d8 && addr == 0x803000))
        return 0;
    mmio_count++;
    for (unsigned i = 0; i < width; i++) {
        U offset = addr - 0x800000 + i;
        if (write) registers[offset] = *value >> (8*i);
        else *value |= (U)registers[offset] << (8*i);
    }
    return 1;
}

static int probe(int synthetic)
{
    static uint8_t memory[0xa00000];
    memset(memory, 0, sizeof memory);
    Cpu cpu = {.memory=memory, .size=sizeof memory, .pc=0x10000, .cpsr=0xd3};
    if (synthetic)
        cpu.device = replay;
    memset(registers, 0, sizeof registers);
    queries = reads = mmio_count = 0;
    mode = synthetic;
    cpu.model_cp15 = synthetic >= 4;
    load_constants(&cpu);
    cpu.board_map = 1;
    run_until(&cpu, 0x9e5c8, 1000000);
    if (cpu.stop)
        return 1;
    U tail[32] = {0};
    unsigned n = 0;
    unsigned limit = mode == 5 ? 50000000u : 5000000u;
    while (!cpu.stop && n < limit) {
        if (mode == 5 && cpu.pc == 0x9e1d8) {
            if (cpu.r[0] != 0xf000 - queries || cpu.r[2] != 4)
                return 1;
            queries++;
        }
        if (mode == 5 && cpu.pc == 0xa85f4) {
            printf("synthetic empty flash scan finished after %u reads\n", queries);
            return queries != 61441;
        }
        cpu.site = cpu.pc;
        tail[n++ % 32] = cpu.pc;
        execute_one(&cpu);
    }
    if (!cpu.stop) {
        printf("step limit after %u device reads\n", reads);
        for (unsigned j=0; j<32; j++)
            printf("%x%c",tail[(n+j)%32],j==31?'\n':' ');
        return 1;
    }
    printf("reset path boundary site=%#x next=%#x reason=%u detail=%#x lr=%#x\n",
           cpu.site, cpu.pc, cpu.stop, cpu.detail, cpu.r[14]);
    printf("r0=%x r1=%x r2=%x\n",cpu.r[0],cpu.r[1],cpu.r[2]);
    printf("%u synthetic register accesses\n", mmio_count);
    if (mode == 5) return 1;
    if (!synthetic)
        return !(cpu.site == 0x95ce8 && cpu.stop == BAD_ADDRESS && cpu.detail == 0x80012c);
    if (synthetic == 1)
        return !(cpu.site == 0x8ecac && cpu.stop == BAD_ADDRESS && cpu.detail == 0x803000);
    if (synthetic == 2)
        return !(cpu.site == 0x97d04 && cpu.stop == BAD_ADDRESS && cpu.detail == 0xc0000120);
    if (synthetic == 3)
        return !(cpu.site == 0x109d8 && cpu.stop == PLATFORM);
    return !(cpu.site == 0x8e3d8 && cpu.stop == BAD_ADDRESS && cpu.detail == 0x803000 &&
             cpu.r[1] == 0xff00 && cpu.r[2] == 4);
}


int main(void)
{
    if (probe(0)) return 1;
    puts("synthetic local register storage");
    if (probe(1)) return 1;
    puts("include flash controller configuration registers");
    if (probe(2)) return 1;
    puts("add synthetic counter");
    if (probe(3)) return 1;
    puts("add CP15 register storage");
    if (probe(4)) return 1;
    puts("simulate all-FF records");
    return probe(5);
}

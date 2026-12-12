#include "machine.h"
#include "storage.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "storage FAIL line %d %s at %#x stop=%u detail=%#x\n", \
    __LINE__, #x, cpu.site, cpu.stop, cpu.detail); exit(1); } } while (0)
static uint8_t memory[0xa00000];
static Cpu cpu = {.memory=memory, .size=sizeof memory, .cpsr=0xd3};
static unsigned cursor, remain, blocks, busy;
static U offsets[32];

static U status(void)
{
    if (busy) {
        busy--;
        return 0xc0000000;
    }
    return 0x40000000;
}
static void select_line(U cmd)
{
    CHECK((cmd & 0xff00001fu) == 0x65000000 && !remain);
    cursor = cmd & 0xffffff;
    remain = 8;
    busy = 1;
    CHECK(blocks < 32);
    offsets[blocks++] = cursor;
}
static U data(void)
{
    CHECK(remain);
    remain--;
    U word = 0;
    for (unsigned i = 0; i < 4; i++, cursor++)
        word |= ((cursor * 37u + cursor / 17u) & 255u) << (8*i);
    return word;
}
static int device(U site, U addr, unsigned width, int write, U *value)
{
    (void)site;
    if (width != 4)
        return 0;
    if (addr == 0x803000) {
        if (write) select_line(*value);
        else *value = status();
    } else if (addr == 0x803008 && !write) {
        *value = data();
    } else return 0;
    return 1;
}

static void compare(U offset, U n)
{
    uint8_t ref[132];
    FlashReader reader = {status, data, select_line};
    memset(ref, 0xa5, sizeof ref);
    memset(memory+0x430000, 0xa5, sizeof ref);
    busy = 1;
    blocks = 0;
    CHECK(read_records(&reader, offset, ref, n) == n);
    U trace[32], count = blocks;
    memcpy(trace, offsets, count * 4);
    busy = 1;
    blocks = 0;
    cpu.pc = 0x9e1d8;
    cpu.r[0] = offset;
    cpu.r[1] = 0x430000;
    cpu.r[2] = n;
    cpu.r[13] = 0x43ff00;
    cpu.r[14] = 0x8000;
    run_until(&cpu, 0x8000, 100000);
    CHECK(!cpu.stop && cpu.r[0] == n);
    CHECK(count == blocks && !memcmp(trace, offsets, count * 4));
    CHECK(!memcmp(memory+0x430000, ref, sizeof ref));
}

int main(void)
{
    load_constants(&cpu);
    cpu.board_map = 1;
    cpu.device = device;
    for (unsigned start = 0; start < 32; start++)
        for (unsigned size = 0; size <= 128; size++)
            compare(0xf000 + start, size);
    compare(0xf000, 4);
    CHECK(blocks == 1 && offsets[0] == 0xff00);
    puts("4129 synthetic flash read cases, offsets and FIFO contents OK");
    return 0;
}

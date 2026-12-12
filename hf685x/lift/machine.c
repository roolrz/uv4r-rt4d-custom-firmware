#include "machine.h"

static int bank_number(U status)
{
    switch (status & 31) {
    case 0x10: case 0x1f: return 0;
    case 0x11: return 1;
    case 0x12: return 2;
    case 0x13: return 3;
    case 0x17: return 4;
    case 0x1b: return 5;
    default: return -1;
    }
}

void set_status(Cpu *s, U status)
{
    int old = bank_number(s->cpsr), next = bank_number(status);
    if (old < 0 || next < 0) {
        fault(s, BAD_MODE, status);
        return;
    }
    if (old != next) {
        s->bank[old][0] = s->r[13];
        s->bank[old][1] = s->r[14];
        s->bank[old][2] = s->spsr;
        s->r[13] = s->bank[next][0];
        s->r[14] = s->bank[next][1];
        s->spsr = s->bank[next][2];
        if (old == 1 || next == 1)
            for (unsigned i = 0; i < 5; i++) {
                U temp = s->r[i+8];
                s->r[i+8] = s->fiq[i];
                s->fiq[i] = temp;
            }
    }
    s->cpsr = status;
    if (status & 32)
        fault(s, THUMB, s->pc);
}

void execute_one(Cpu *s)
{
    s->remaining = 1;
    s->breakpoint = UINT32_MAX;
    s->site = s->pc;
    if (!s->stop) execute_block(s);
}

void run_until(Cpu *s, U end, U limit)
{
    s->remaining = limit;
    s->breakpoint = end;
    while (!s->stop && s->pc != end) {
        s->site = s->pc;
        if (!s->remaining) {
            fault(s, STEP_LIMIT, s->pc);
            return;
        }
        execute_block(s);
    }
}

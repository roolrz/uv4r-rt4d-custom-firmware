#ifndef HF685X_MACHINE_H
#define HF685X_MACHINE_H
#include <stdint.h>
#include <stddef.h>
#include <limits.h>

/* Offline, little-endian ARM state. Addresses are checked offsets into
 * simulated memory. No host pointer is derived from a peripheral address. */
typedef uint32_t U;
typedef uint64_t Wide;
enum { RUNNING, BAD_ADDRESS, NO_CODE, STEP_LIMIT, PLATFORM, THUMB, UNDEFINED, BAD_MODE, WAIT_INTERRUPT };
typedef struct {
    U r[15], pc, cpsr, spsr;
    U bank[6][3], fiq[5];
    uint8_t *memory;
    size_t size;
    U stop, detail, site;
    U remaining, breakpoint;
    U model_cp15, control, c9, board_map;
    /* A replay callback returns false when an operation is not modeled. */
    int (*device)(U site, U addr, unsigned width, int write, U *value);
} Cpu;
void execute_one(Cpu *);
void execute_block(Cpu *);
void load_constants(Cpu *);
void run_until(Cpu *, U, U);
static inline void fault(Cpu *s, U reason, U detail)
{
    if (!s->stop) {
        s->stop = reason;
        s->detail = detail;
    }
}

/* Sequential instructions and local jumps stay inside generated C.
 * Preserve the faulting site, including on the last step of a slice. */
static inline int begin_step(Cpu *s, U pc)
{
    if (s->stop) return 0;
    s->pc = pc;
    if (!s->remaining || pc == s->breakpoint) return 0;
    s->remaining--;
    s->site = pc;
    s->pc = pc + 4;
    return 1;
}

static inline int mapped(Cpu *s, U addr, unsigned width, int write)
{
    Wide end = (Wide)addr + width;
    if (end > s->size)
        return 0;
    if (!s->board_map)
        return 1;
    return (!write && addr >= 0x10000 && end <= 0x16d7c8) ||
           (addr >= 0x400000 && end <= 0x440000) ||
           (addr >= 0x900000 && end <= 0x940000);
}

static inline U read_mem(Cpu *s, U addr, unsigned width)
{
    if (!mapped(s, addr, width, 0)) {
        U value = 0;
        if (s->device && s->device(s->site, addr, width, 0, &value))
            return value;
        fault(s, BAD_ADDRESS, addr);
        return 0;
    }
    U v = 0;
    for (unsigned i = 0; i < width; ++i)
        v |= (U)s->memory[addr + i] << (8 * i);
    return v;
}

static inline void write_mem(Cpu *s, U addr, U v, unsigned width)
{
    if (!mapped(s, addr, width, 1)) {
        if (s->device && s->device(s->site, addr, width, 1, &v))
            return;
        fault(s, BAD_ADDRESS, addr);
        return;
    }
    for (unsigned i = 0; i < width; ++i)
        s->memory[addr + i] = v >> (8 * i);
}

static inline U bit(U n, unsigned pos) { return (n >> pos) & 1; }
static inline U carry(Cpu *s) { return bit(s->cpsr, 29); }
static inline void set_c(Cpu *s, U c)
{
    s->cpsr = (s->cpsr & ~0x20000000u) | (c << 29);
}

static inline U nz(Cpu *s, U value)
{
    s->cpsr = (s->cpsr & 0x3fffffffu) | (value & 0x80000000u) | ((U)!value << 30);
    return value;
}

static inline U add_flags(Cpu *s, U a, U b, U c)
{
    Wide result = (Wide)a + b + c;
    U v = (U)result;
    set_c(s, result >> 32);
    s->cpsr = (s->cpsr & ~0x10000000u) | ((~(a ^ b) & (v ^ a) & 0x80000000u) >> 3);
    return nz(s, v);
}

enum { LSL, LSR, ASR, ROR, RRX };
static inline U shift(Cpu *s, U v, U kind, U n, int update)
{
    U c = carry(s), out = v;
    if (kind == RRX) {
        out = (v >> 1) | (c << 31);
        c = v & 1;
    } else if (n) {
        switch (kind) {
        case LSL:
            c = n <= 32 ? bit(v, 32 - n) : 0;
            out = n < 32 ? v << n : 0;
            break;
        case LSR:
            c = n <= 32 ? bit(v, n - 1) : 0;
            out = n < 32 ? v >> n : 0;
            break;
        case ASR:
            c = bit(v, n < 32 ? n - 1 : 31);
            out = (int32_t)v >> (n < 32 ? n : 31);
            break;
        case ROR:
            n &= 31;
            out = n ? ((v >> n) | (v << (32 - n))) : v;
            c = out >> 31;
            break;
        }
    }
    if (update)
        set_c(s, c);
    return out;
}

static inline U saturate(Cpu *s, int64_t x)
{
    if (x >= INT32_MIN && x <= INT32_MAX)
        return (U)x;
    s->cpsr |= 1u << 27;
    return x > 0 ? INT32_MAX : 0x80000000u;
}

static inline U accumulate(Cpu *s, int64_t x)
{
    if (x < INT32_MIN || x > INT32_MAX)
        s->cpsr |= 1u << 27;
    return (U)x;
}

static inline void exchange(Cpu *s, U addr)
{
    if (addr & 1)
        fault(s, THUMB, addr);
    s->pc = addr & ~3u;
}
void set_status(Cpu *, U);
#endif

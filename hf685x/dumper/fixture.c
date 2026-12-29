/* QEMU versatilepb only. Trap both MMIO pages and reject any flash
 * transaction other than JEDEC identification and sequential burst reads. */
#include <stdint.h>
#define REG(addr) (*(volatile uint32_t *)(addr))
#define ID REG(0x500000)
#define CAPACITY REG(0x500004)
#define LIMIT REG(0x500008)
#define FINISHED REG(0x50000c)
#define COUNT REG(0x500010)
#define READ_BYTES REG(0x500014)
#define ERROR_LINE REG(0x500018)
#define BAD_ADDR REG(0x50001c)
#define ENTRY REG(0x500020)
#define READER_SIZE REG(0x500024)
#define SOURCE 0x1000000u
#define WIRE ((volatile uint8_t *)0x2000000u)
#define CHECK(ok) do { if (!(ok)) { BAD_ADDR = addr; ERROR_LINE = __LINE__; \
                                    FINISHED = 1; for (;;) {} } } while (0)

__asm__(".global _start\n_start:\n ldr sp,=0x780000\n bl main\n b .\n"
        ".global bus\nbus:\n ldr sp,=0x710000\n push {r0-r12,lr}\n"
        " mrs r2,spsr\n orr r2,r2,#0xc0\n msr cpsr_c,r2\n mov r1,lr\n"
        " msr cpsr_c,#0xd7\n push {r1,r2}\n mov r0,sp\n"
        " mrc p15,0,r1,c6,c0,0\n bl emulate\n pop {r1,r2}\n"
        " msr cpsr_c,r2\n mov lr,r1\n msr cpsr_c,#0xd7\n"
        " pop {r0-r12,lr}\n subs pc,lr,#4\n");
extern void bus(void);
static uint32_t remaining, identified, configured, busy;

void emulate(uint32_t *frame, uint32_t addr)
{
    uint32_t pc = frame[15] - 8;
    CHECK(pc >= ENTRY && pc - ENTRY < READER_SIZE);
    uint32_t op = REG(pc);
    unsigned rd = (op >> 12) & 15;
    CHECK((op & 0x0f600000) == 0x05000000 && rd != 13 && rd != 15);
    uint32_t *reg = rd == 14 ? frame : frame + 2 + rd;
    int read = op & (1u << 20);
    if (addr == 0x803000) {
        if (read) {
            *reg = 0x40000000u | (busy ? 0x80000000u : 0);
            busy = 0;
        } else {
            CHECK(!remaining && !busy);
            if (!identified) {
                CHECK(*reg == 0x74000000);
                identified = 1;
            } else {
                CHECK(CAPACITY && READ_BYTES < 2 * CAPACITY);
                CHECK(*reg == (0x65000000u | (READ_BYTES & (CAPACITY - 1))));
                remaining = 8;
            }
            busy = 1;
        }
    } else if (addr == 0x803010) {
        CHECK(read && identified && !busy);
        *reg = ID;
    } else if (addr == 0x803008) {
        CHECK(read && remaining && !busy);
        *reg = REG(SOURCE + (READ_BYTES & (CAPACITY - 1)));
        READ_BYTES += 4;
        --remaining;
    } else if (addr == 0x802208) {
        CHECK(read && configured);
        *reg = 1u << 20;
    } else if (addr == 0x80220c) {
        CHECK(!read && configured && COUNT < LIMIT && *reg < 256);
        WIRE[COUNT++] = (uint8_t)*reg;
        if (COUNT == LIMIT) {
            CHECK(READ_BYTES == 2 * CAPACITY && !remaining);
            FINISHED = 1;
            for (;;) {}
        }
    } else if (addr == 0x802200) {
        CHECK(!read && *reg == 0xe01b);
        configured = 1;
    } else if (addr == 0x802008 || addr == 0x802880) {
        if (read) *reg = 0xffffffffu;
        else CHECK(*reg == (addr == 0x802008 ? 0xfffffffdu : 0xfffffff0u));
    } else if (addr == 0x802800 || addr == 0x802804) {
        CHECK(!read && *reg == 120);
    } else if (addr == 0x802204) {
        CHECK(!read && *reg == 0x1040);
    } else {
        CHECK(!read && (addr == 0x802210 || addr == 0x802218 || addr == 0x80221c) && !*reg);
    }
}

int main(void)
{
    volatile uint32_t *table = (volatile uint32_t *)0x600000;
    for (uint32_t i = 0; i < 4096; ++i)
        table[i] = i < 64 && i != 8 ? (i << 20) | 0xc12 : 0;
    table[0xfff] = 0x600c12;
    REG(0x6f0010) = 0xe51ff004;
    REG(0x6f0014) = (uint32_t)bus;
    __asm__ volatile("mcr p15,0,%0,c2,c0,0\n mcr p15,0,%1,c3,c0,0\n"
                     "mcr p15,0,%0,c8,c7,0\n mrc p15,0,r2,c1,c0,0\n"
                     "orr r2,r2,#1\n orr r2,r2,#8192\n mcr p15,0,r2,c1,c0,0\n nop\n nop\n nop"
                     :: "r"(table),"r"(~0u):"r2","memory");
    ((void (*)(void))ENTRY)();
    return 1;
}

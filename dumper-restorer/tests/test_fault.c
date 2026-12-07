#include <stdint.h>

#define MMIO(address) (*(volatile uint32_t *)(address))
extern int load_byte(uint32_t address);

static void semihost(uint32_t operation, const void *parameter)
{
    register uint32_t r0 __asm("r0") = operation;
    register const void *r1 __asm("r1") = parameter;
    __asm volatile("bkpt 0xab" : "+r"(r0) : "r"(r1) : "memory");
}

int main(void)
{
    /* The substitute Cortex-M4 denies reads from one otherwise accessible SRAM region. */
    MMIO(0x20001000u) = 0x42;
    MMIO(0x20001100u) = 0x99;
    MMIO(0xe000ed9cu) = 0x20001010u;      /* MPU_RBAR: base, VALID, region 0 */
    MMIO(0xe000eda0u) = (4u << 1) | 1u;  /* MPU_RASR: 32 bytes, no access */
    MMIO(0xe000ed94u) = 5u;               /* MPU_CTRL: enable, default map elsewhere */
    __asm volatile("dsb; isb" ::: "memory");
    int good = load_byte(0x20001000u) == -1 && load_byte(0x20001100u) == 0x99;
    const uint32_t exit_data[] = {0x20026u, !good};
    semihost(4, good ? "Dumper reports a CPU read fault and continues serving reads\n" : "Dumper fault test failed\n");
    semihost(0x20, exit_data);
    for (;;) {}
}

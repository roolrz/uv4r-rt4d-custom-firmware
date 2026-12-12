/* UART in QEMU versatilepb. The linker binds ram to guest address zero. */
extern uint8_t ram[0x800000];
static void print(const char *s)
{
    while (*s) *(volatile U *)0x101f1000=*s++;
}
static void hex(U value)
{
    for (int i=28;i>=0;i-=4)
        *(volatile U *)0x101f1000="0123456789abcdef"[(value>>i)&15];
    print(" ");
}
#define CHECK(x) do { if (!(x)) { print("FAIL "); hex(kind); hex(trial); hex(cpu.pc); hex(__LINE__); print(#x "\n"); for (;;) {} } } while (0)

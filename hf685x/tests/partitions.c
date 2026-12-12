#include <stdint.h>
#define WORD(addr) (*(volatile uint32_t *)(addr))
#define READY (*(volatile uint8_t *)0x421ec6)
#define MAGIC 0x45503130u
static void print(const char *s)
{
    while (*s) WORD(0x101f1000) = *s++;
}
#define CHECK(x) do { if (!(x)) { print("FAIL " #x "\n"); for (;;) {} } } while (0)
static uint32_t scratch[16], records[16*4];
static unsigned scenario, reads, releases, grows;

void *reserve(unsigned size)
{
    CHECK(size == 64);
    return scenario == 1 ? 0 : scratch;
}
void release(void *p)
{
    CHECK(p == scratch);
    releases++;
}
void *grow(void *p, unsigned n)
{
    CHECK(p == (grows ? records : 0));
    grows++;
    CHECK(n == grows*64 && n <= sizeof records);
    return scenario == 2 ? 0 : records;
}

int fixture(int32_t offset, uint32_t *dst, unsigned size)
{
    unsigned call = reads++;
    CHECK(call < 0xf002);
    if (size == 4) {
        CHECK(offset == (int32_t)(0xf000 - call));
        if (scenario == 3) return -1;
        *dst = scenario == 4 || call != 7 ? 0 : MAGIC;
        return 4;
    }
    CHECK(size == 64 && dst == scratch);
    unsigned index = call - 8;
    CHECK(offset == (int32_t)(0xeff9 - index * 64));
    if (scenario == 5) return -1;
    for (unsigned i = 0; i < 16; i++)
        ((volatile uint32_t *)dst)[i] = 0;
    if (index < 3) {
        dst[0] = MAGIC;
        dst[1] = 0x41 + index;
        const char *name = scenario == 6 ? "other" : "beken_onchip_crc";
        char *field = (char *)(dst + 7);
        for (unsigned i = 0; name[i]; i++)
            field[i] = name[i];
        dst[13] = scenario == 7 && index == 1 ? 0x400000 : 0x2000 - index*0x1000;
        dst[14] = 0x1000;
    }
    return 64;
}

void test(void)
{
    unsigned (*find)(const char *) = (void *)0xa848c;
    unsigned (*scan)(void) = (void *)0xa84dc;
    CHECK(find("beken_onchip") == 0x15ab4c);
    CHECK(find("beken_onchip_crc") == 0x15ab18);
    CHECK(!find("other"));
    for (scenario = 0; scenario < 8; scenario++) {
        reads = releases = grows = 0;
        READY = 0;
        WORD(0x421ec8) = WORD(0x421ecc) = 0;
        unsigned n = scan();
        if (scenario == 0 || scenario == 6) {
            CHECK(n == 3 && READY && reads == 12 && grows == 3);
            CHECK(records[1] == 0x41 && records[33] == 0x43);
            CHECK(scan() == 3 && reads == 12);
        } else {
            CHECK(!n && !READY);
        }
        CHECK(releases == (scenario != 1));
        if (scenario == 4) CHECK(reads == 0xf001);
    }
    print("partition reverse scan, caching, missing table and error branches OK\ndone\n");
    for (;;) {}
}
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n b test\n");

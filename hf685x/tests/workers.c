#include <stdint.h>
#define MEM(t,a) (*(t volatile *)(a))
#define WORD(a) MEM(uint32_t,a)
static void print(const char *s) { while (*s) WORD(0x101f1000) = *s++; }
#define CHECK(v) do { if (!(v)) { print("FAIL " #v "\n"); for (;;) {} } } while (0)

static unsigned active, attempts, events, sent;
static uint16_t packet[16];
static const unsigned queues[] = {0x42ed4c,0x42f450,0x42ed80,0x42ea9c,0x42ead0,0x42f3e8};
static const unsigned consumers[] = {0x70eb8,0x46480,0x3b248,0x8598c,0x3f648,0x4d9d4};

int send_mock(unsigned q, void **p, unsigned n)
{
    CHECK(q == 0x490000 + 4*active && n == 4 && *p == packet);
    sent++;
    return -3;
}

void observe(unsigned a, unsigned b, unsigned c, unsigned target)
{
    if (target == 0x4e438 || target == 0x45c00 || target == 0x4e434) {
        events = events * 10 + (target == 0x4e438 ? 1 : target == 0x45c00 ? 2 : 3);
        return;
    }
    if (target == 0xa0a6c) {
        CHECK(active == 1 && a == (unsigned)packet);
        events += 10;
        return;
    }
    CHECK(target == consumers[active] || (active == 1 && target == 0x4e43c));
    if (active == 1 || active == 3 || active == 4)
        CHECK(a == (unsigned)packet);
    else
        CHECK(a == packet[3] && b == (unsigned)packet && c == (uint16_t)(packet[4] + 12));
    events++;
}

/* Restart at a fresh stack between non-returning workers. */
__asm__(".global start_worker\nstart_worker:\n ldr sp, =0x780000\n bx r0\n");
extern void start_worker(unsigned) __attribute__((noreturn));

int recv_mock(unsigned q, void **out, unsigned n, int wait)
{
    CHECK(q == queues[active] && n == 4 && wait == -1);
    if (++attempts == 1)
        return -1;
    if (attempts == 2) {
        CHECK(!events);
        *out = packet;
        return 0;
    }
    CHECK(events == (active == 1 ? 11u : 1u));
    events = attempts = 0;
    if (++active < 6)
        start_worker(0x7e9c4 + 56 * active);
    print("six worker loops, retry and delivery OK\ndone\n");
    for (;;) {}
}

static unsigned scenario, call_index;

unsigned platform_mock(unsigned arg, unsigned site)
{
    static const unsigned full[] = {
        0x7f290,0x4cab8,0x4d150,0x9c260,0x3f1c8,0x47cf4,0x9873c,
        0x4d8cc,0x484c4,0x483f8,0x40084,0x40118,0x4019c,0x94430,0x40200
    };
    static const unsigned limited[] = {0x4d8cc,0x9c260,0x40260};
    CHECK(call_index < (scenario == 2 ? 3u : 15u));
    CHECK(site == (scenario == 2 ? limited : full)[call_index]);
    call_index++;
    if (site == 0x9873c) CHECK(arg == 50);
    if (site == 0x483f8) CHECK(arg == 1);
    if (site == 0x40118) CHECK(arg == 24000);
    if (site == 0x4019c) CHECK(arg == 8000);
    return scenario == 1;
}

static void services(void)
{
    static const unsigned index[] = {0,3,1,7,4,8};
    static const unsigned priority[] = {7,10,8,11,10,8};
    static const unsigned bytes[] = {5120,3072,3072,3072,6144,1024};
    for (scenario = 0; scenario < 3; scenario++) {
        for (unsigned i = 0x400020; i < 0x438838; i += 4)
            WORD(i) = i < 0x411bf0 ? WORD(0x15bbf8 + i - 0x400020) : 0;
        ((void (*)(void))0xa10f4)();
        ((void (*)(void))0xa1e7c)();
        ((int (*)(unsigned,const char *,unsigned,unsigned))0xa0468)(0x4204e4,"test",0x500000,65536);
        MEM(uint8_t,0x41b906) = scenario == 2 ? 2 : 0;
        WORD(0x42eb04 + 24) = 0x1234;
        WORD(0x42ed28 + 24) = 0x5678;
        call_index = 0;
        ((void (*)(void))0x7ef28)();
        CHECK(call_index == (scenario == 2 ? 3u : scenario == 1 ? 15u : 5u));
        CHECK(WORD(0x42eb04 + 24) == 0x1234 && WORD(0x42ed28 + 24) == 0x5678);
        CHECK(WORD(0x42ed28+8) == 0x42f1b4 && WORD(0x42ed28+20) == 0x42f41c);
        for (unsigned i = 0; i < 6; i++) {
            unsigned t = WORD(0x42eb04 + 4*index[i]);
            unsigned q = WORD(0x42ed28 + 4*index[i]);
            CHECK(q == queues[i]);
            if (scenario == 2 && i != 0 && i != 3 && i != 5) {
                CHECK(t < 0x500000);
                continue;
            }
            CHECK(t >= 0x500000 && t < 0x510000);
            CHECK(WORD(t+32) == 0x7e9c4 + 56*i && WORD(t+44) == bytes[i]);
            CHECK(MEM(uint8_t,t+53) == priority[i] && WORD(t+68) == 5);
            CHECK(MEM(uint16_t,q+32) == 4 && MEM(uint16_t,q+34) == 64);
        }
    }
    print("three startup paths, worker handles, stacks and queues OK\n");
}

void test(void)
{
    services();
    unsigned (*lookup)(unsigned) = (void *)0x7eb24;
    int (*post)(unsigned,void *,unsigned,unsigned) = (void *)0x7eb60;
    for (active = 0; active < 9; active++) {
        WORD(0x42eb04 + 4*active) = 0x480000 + 4*active;
        WORD(0x42ed28 + 4*active) = 0x490000 + 4*active;
        CHECK(lookup(0x480000 + 4*active) == 0x490000 + 4*active);
        CHECK(post(123, packet, 32, 0x480000 + 4*active) == -3);
    }
    CHECK(sent == 9 && !lookup(123));
    WORD(0x42eb24) = 0x480000;
    CHECK(lookup(0x480000) == 0x490000);
    print("nine queue mappings, duplicates and no-match OK\n");
    for (unsigned i = 0; i < 2; i++)
        for (unsigned action = 0; action <= 6; action++)
            for (unsigned mode = 0; mode <= 6; mode++) {
                MEM(uint16_t,0x411c04) = i;
                MEM(uint16_t,0x411c08 + 2*(1-i)) = action;
                MEM(uint16_t,0x4176ac) = mode;
                events = 0;
                ((void (*)(void))0x3e55c)();
                CHECK(MEM(uint16_t,0x411c04) == 1-i);
                CHECK(events == (action == 1 ? 1u : action != 5 ? 0u : mode == 4 ? 3u : 23u));
            }
    print("98 frame completion branches OK\n");
    active = 1;
    for (unsigned i = 0; i < 3; i++) {
        events = 0;
        packet[0] = (i + 7) << 8;
        ((void (*)(void *))0x3f5c0)(packet);
        CHECK(events == (i == 1 ? 10u : 11u));
    }
    packet[3] = 0x12f7;
    packet[4] = 21;
    active = events = 0;
    start_worker(0x7e9c4);
}
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n b test\n");

/* Run through both layers without replacing allocation, routing or IPC. */
#include <stdint.h>
typedef uint32_t U;
#define MEM(type, addr) (*(type volatile *)(addr))
#define WORD(addr) MEM(U, addr)
static void print(const char *s)
{
    while (*s) WORD(0x101f1000) = *s++;
}
#define CHECK(x) do { if (!(x)) { print("FAIL " #x "\n"); for (;;) {} } } while (0)

static void run_tests(void)
{
    for (U i = 0x400020; i < 0x438838; i += 4)
        WORD(i) = i < 0x411bf0 ? WORD(0x15bbf8 + i - 0x400020) : 0;
    ((void (*)(void))0xa10f4)();
    ((void (*)(void))0xa1e7c)();
    ((int (*)(U,const char *,U,U))0xa0468)(0x4204e4,"test",0x500000,65536);
    ((int (*)(U,const char *,U,U,U,U))0x9f698)(0x42ed4c,"sp",0x42eb28,4,512,0);
    WORD(0x42eb04) = 0x460000;
    WORD(0x42ed28) = 0x42ed4c;
    ((int (*)(U,U))0xa09e0)(0x520000, 0x520100);
    U baseline = WORD(0x4204e4 + 28);
    static uint8_t frame[520];
    for (U i = 0; i <= 512; i++) {
        U id = 0x1200 + i;
        frame[6] = i >> 8;
        frame[7] = i;
        for (U j = 0; j < i; j++)
            frame[8+j] = i ^ j;
        if (!i)
            ((void (*)(U))0x2d39c)(id);
        else
            ((void (*)(void *,U))0x3071c)(frame, id);
        CHECK(MEM(uint16_t,0x42ed4c+36) == 1);
        U p = 0;
        CHECK(((int (*)(U,U *,U,int))0x9f81c)(0x42ed4c,&p,4,0) == 0);
        CHECK((p >= 0x500000 && p < 0x510000) || (p >= 0x520000 && p < 0x520100));
        if (i < 32) CHECK(p == 0x520018);
        if (i > 256) CHECK(p == 0x500018);
        CHECK(MEM(uint16_t,p+6) == id && MEM(uint16_t,p+8) == i);
        for (U j = 0; j < i; j++)
            CHECK(MEM(uint8_t,p+10+j) == frame[8+j]);
        CHECK(MEM(uint8_t,p+10+i) == 255 && MEM(uint8_t,p+11+i) == 255);
        ((void (*)(U))0xa0a6c)(p);
        CHECK(WORD(0x4204e4+28) == baseline);
        CHECK(WORD(0x438600+28) == 208);
    }
    print("513 message allocation, queue and release cycles OK\n");
    /* A synthetic current thread permits nonblocking event waits. No
     * queue, event, ring or heap function is intercepted in this test. */
    WORD(0x438680) = 0x460000;
    U event = 0x423558;
    CHECK(!((int (*)(U,const char *,U))0x9f01c)(event,"rx",0));
    U ring = ((U (*)(U))0xaa524)(1024);
    CHECK(ring && MEM(uint16_t,ring+8)==1024);
    WORD(0x423554) = ring;
    static uint8_t output[1024];
    for (U i=0; i<257; i++) {
        U n = (i*73)%513;
        for (U j=0; j<n; j++) frame[j] = i+j;
        ((void (*)(void *,U))0x4d1c0)(frame,n);
        ((void (*)(void *,U))0x4d1c0)(frame,n);
        U bits = 0;
        typedef int (*Wait)(U,U,U,int,U *);
        CHECK(!((Wait)0x9f158)(event,1,5,0,&bits) && bits==1);
        CHECK(((Wait)0x9f158)(event,1,5,0,&bits)==-2);
        CHECK(((U (*)(U))0xaa1c4)(ring)==2*n);
        CHECK(((U (*)(U,void *,U))0xaa448)(ring,output,1024)==2*n);
        for (U j=0; j<n; j++) CHECK(output[j]==frame[j] && output[n+j]==frame[j]);
    }
    print("257 serial ring and event round trips OK\n");
    /* The dispatcher releases type-zero messages while the gate is set. */
    WORD(0x42eb14) = 0x460000;
    MEM(uint16_t,0x4179a0) = 90;
    MEM(uint8_t,0x4179a2) = 1;
    U available = WORD(0x4204e4+28);
    frame[0]=0x68; frame[6]=0; frame[7]=0; frame[8]=0x10;
    for (U i=90; i; i--) {
        ((void (*)(void *,U))0x40364)(frame,9);
        U packet=0;
        CHECK(!((int (*)(U,U *,U,int))0x9f81c)(0x42ed4c,&packet,4,0));
        CHECK(packet && MEM(uint8_t,packet)==0x68);
        ((void (*)(U))0x3f648)(packet);
        CHECK(MEM(uint16_t,0x4179a0)==i-1);
        CHECK(MEM(uint8_t,0x4179a2)==(i>1));
    }
    CHECK(WORD(0x4204e4+28)==available);
    ((void (*)(void))0x4cb44)();
    U packet=0;
    CHECK(!((int (*)(U,U *,U,int))0x9f81c)(0x42ed4c,&packet,4,0));
    CHECK(WORD(packet)==0x04000300 && WORD(packet+4)==0x12ee0002);
    CHECK(WORD(packet+8)==2 && MEM(uint16_t,packet+12)==0xffff);
    ((void (*)(U))0xa0a6c)(packet);
    print("90 dispatch releases, gate clear and close message OK\ndone\n");
}
void test(void)
{
    run_tests();
    for (;;) {}
}
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n b test\n");

#include <stdint.h>
#define RAM(T,addr) (*(T volatile *)(addr))
#define USED RAM(uint16_t,0x422d4c)
#define EXPECT RAM(uint16_t,0x42354e)
#define GATE RAM(uint8_t,0x4179a2)
#define COUNT RAM(uint16_t,0x4179a0)
#define MODE RAM(uint8_t,0x423978)
static void print(const char *s) { while (*s) RAM(unsigned,0x101f1000) = *s++; }
#define CHECK(x) do { if (!(x)) { print("FAIL " #x "\n"); for(;;) {} } } while (0)
static uint8_t buffer[5120], block[1024], wire[1024];
static unsigned now, delivered, trace, closed, logs;
static void reset(void) { ((void (*)(void))0x4cb00)(); }
static void feed(uint8_t *p,unsigned n)
{
    ((void (*)(uint8_t *,unsigned))0x4cbf8)(p,n);
    trace = trace*31 + EXPECT + (USED<<16) + MODE;
}
static unsigned allocations;
void *alloc_mock(unsigned bytes)
{
    allocations++;
    CHECK((allocations==1 && bytes==5120) || (allocations==2 && bytes==1024));
    return allocations==1 ? buffer : block;
}
unsigned find_mock(unsigned name) { CHECK(name==0xd281a); return 0x700100; }
int register_mock(unsigned dev, unsigned callback)
{
    CHECK(dev==0x700100 && callback==0x4d204);
    return 17;
}
int debug_mock(unsigned n) { CHECK(!n); return !now; }
void log_mock(void) { logs++; }
unsigned tick_mock(void) { return now; }
void close_mock(void) { closed++; }
void standard_mock(uint8_t *p,unsigned n)
{
    CHECK(p[0]==0x68 && p[n-1]==0x10 && n==9u+p[6]*256u+p[7]);
    for (unsigned i=0; i<n; i++) trace = trace*31+p[i];
    delivered++;
}
void wrapped_mock(uint8_t *p,unsigned n)
{
    CHECK(p[0]==0x5f && p[1]==0x5f && p[n-2]==0x55 && p[n-1]==0xaa);
    CHECK(n==6u+p[2]+256u*p[3]);
    for (unsigned i=0; i<n; i++) trace = trace*31+p[i];
    delivered++;
}
static void standard(uint8_t *p,unsigned n)
{
    p[0]=0x68; p[6]=(n-9)>>8; p[7]=n-9; p[n-1]=0x10;
}
void test(void)
{
    CHECK(((int (*)(void))0x4cab8)()==17);
    CHECK(allocations==2 && RAM(uint8_t *,0x41799c)==buffer && RAM(uint8_t *,0x4179a4)==block);
    reset();
    RAM(uint8_t,0x411bf6)=1;
    RAM(uint8_t,0x42597c)=1;
    feed(wire,0); feed(wire,3);
    CHECK(closed==1 && logs==5);
    RAM(uint8_t,0x411bf6)=0;
    now=123;
    for (unsigned n=9; n<=1024; n++) {
        GATE=COUNT=0;
        standard(wire,n);
        unsigned split = (n*73+19)%(n+1);
        if (split>n) split=n;
        feed(wire,split); feed(wire+split,n-split);
        CHECK(COUNT==1 && !USED && !EXPECT && !MODE);
        wire[0]=wire[1]=0x5f; wire[2]=n-6; wire[3]=(n-6)>>8;
        wire[n-2]=0x55; wire[n-1]=0xaa;
        feed(wire,4); feed(wire+4,n-4);
        CHECK(!USED && !EXPECT && !MODE && delivered==2*(n-8));
    }
    print("2032 standard and wrapped frame deliveries OK\n");
    COUNT=88;
    wire[0]=0x22; wire[1]=0x33;
    standard(wire+2,25); standard(wire+27,9);
    feed(wire,36);
    CHECK(COUNT==90 && GATE==1 && !USED);
    feed(wire+2,25);
    CHECK(COUNT==90 && !USED);
    GATE=0;
    now=0xffffff80;
    feed(wire+2,3);
    now+=200;
    feed(wire+5,22);
    CHECK(COUNT==91 && !USED);
    GATE=0;
    feed(wire+2,3);
    now+=201;
    feed(wire+27,9);
    CHECK(COUNT==92 && !USED);
    GATE=0;
    wire[35]=0;
    feed(wire+27,9);
    CHECK(USED==9 && EXPECT==9);
    reset();
    wire[33]=4; wire[34]=0;
    feed(wire+27,9);
    CHECK(!USED && !MODE && !EXPECT);
    print("prefix, coalescing, gate, tick wrap, timeout, tail and length checks OK ");
    for (int i=28; i>=0; i-=4) {
        char ch[2]={"0123456789abcdef"[(trace>>i)&15],0};
        print(ch);
    }
    print("\ndone\n");
    for (;;) {}
}
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n b test\n");

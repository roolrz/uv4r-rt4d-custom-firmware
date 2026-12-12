#include "ring.h"
#define RX (*(Ring *volatile *)0x423554)
static void print(const char *s) { while (*s) *(volatile unsigned *)0x101f1000 = *s++; }
#define CHECK(x) do { if (!(x)) { print("FAIL " #x "\n"); for(;;) {} } } while (0)
static unsigned hash = 1, state = 12345;
static unsigned random_word(void) { return state = state*1664525u+1013904223u; }
static void record(unsigned x) { hash = hash*16777619u ^ x; }
static uint8_t storage[1024], payload[1024], frame[1030];
static Ring q = {storage,0,0,1024};
static unsigned waits, sends, parsed, writes, released, scenario, started, size;

static void rings(void)
{
    typedef unsigned (*Transfer)(Ring *,uint8_t *,unsigned);
    const Transfer ops[] = {(Transfer)0xaa224,(Transfer)0xaa304,(Transfer)0xaa448};
    uint8_t data[132];
    for (unsigned i=0; i<8192; i++) {
        if (!(i%256)) {
            q.read = q.write = 0;
            q.capacity = 4*(1+i/256);
        }
        unsigned n = random_word()%133;
        for (unsigned j=0; j<132; j++) data[j] = random_word()>>24;
        unsigned op = random_word()%3;
        unsigned done = ops[op](&q,data,n);
        CHECK(done <= n && done <= (unsigned)q.capacity);
        unsigned used = ((unsigned (*)(Ring *))0xaa1c4)(&q);
        CHECK(used <= (unsigned)q.capacity);
        record(used); record(q.read); record(q.write); record(done);
        for (unsigned j=0; j<132; j++) {
            record(data[j]);
            record(storage[j]);
        }
    }
    print("8192 ring operations ");
    for (int i=28; i>=0; i-=4) {
        char ch[2] = {"0123456789abcdef"[(hash>>i)&15],0};
        print(ch);
    }
    print("\n");
}

int init_mock(unsigned event, unsigned name, unsigned flags)
{
    CHECK(event == 0x423558 && name == 0xd2843 && !flags);
    return 0;
}
unsigned create_mock(unsigned name, unsigned entry, unsigned arg, unsigned stack, unsigned pri, unsigned ticks)
{
    CHECK(name==0xd284e && entry==0x4d0d0 && !arg && stack==1024 && pri==6 && ticks==10);
    return scenario ? 0x700000 : 0;
}
int start_mock(unsigned thread) { CHECK(thread==0x700000); started++; return 0; }
Ring *new_mock(unsigned n)
{
    CHECK(n==1024 && started==scenario);
    q.capacity = n;
    q.read = q.write = 0;
    return &q;
}
int give_mock(unsigned event, unsigned mask)
{
    CHECK(event==0x423558 && mask==1);
    sends++;
    return 0;
}
int wait_mock(unsigned event,unsigned mask,unsigned flags,int timeout,unsigned *out)
{
    CHECK(event==0x423558 && mask==1 && flags==5 && timeout==-1);
    if (!waits++) return -1;
    if (waits == 3) RX = 0;
    CHECK(waits <= 3);
    *out = 1;
    return 0;
}
unsigned read_mock(unsigned device, unsigned offset, uint8_t *dst, unsigned n)
{
    CHECK(device==0x700100 && !offset && (unsigned)dst==0x422d4e && n==5);
    dst[0]=9; dst[1]=10;
    return 2;
}
void parse_mock(uint8_t *src,unsigned n)
{
    CHECK((unsigned)src==0x423578 && n==8);
    CHECK(src[0]==1 && src[1]==2 && src[2]==3 && src[3]==9 && src[4]==10);
    CHECK(src[5]==88 && src[6]==89 && src[7]==90);
    parsed++;
}
unsigned find_mock(unsigned name) { CHECK(name==0xd281a); return 0x700100; }
void *alloc_mock(unsigned n) { CHECK(n==size+6); return frame; }
unsigned write_mock(unsigned dev,unsigned offset,uint8_t *src,unsigned n)
{
    CHECK(dev==0x700100 && !offset && src==frame && n==size+6);
    CHECK(src[0]==0x5f && src[1]==0x5f && src[2]+256u*src[3]==size);
    CHECK(src[n-2]==0x55 && src[n-1]==0xaa);
    for (unsigned i=0; i<size; i++) CHECK(src[i+4]==payload[i]);
    writes++;
    return n;
}
void free_mock(void *p)
{
    CHECK(p==((!released && size) ? payload : frame));
    released++;
}
void test(void)
{
    rings();
    typedef void (*Feed)(const uint8_t *,unsigned);
    Feed feed = (Feed)0x4d1c0;
    RX = 0;
    feed(payload,3);
    CHECK(!sends);
    for (scenario=0; scenario<2; scenario++) {
        CHECK(((int (*)(void))0x4d150)()==0);
        CHECK(RX==&q);
    }
    payload[0]=1; payload[1]=2; payload[2]=3;
    feed(payload,3);
    for (int i=0; i<5; i++) ((volatile uint8_t *)0x422d4e)[i]=86+i;
    ((void (*)(unsigned,unsigned))0x4d204)(0x700100,5);
    CHECK(sends==2);
    ((void (*)(void))0x4d0d0)();
    CHECK(waits==3 && parsed==1 && !RX);
    for (size=0; size<=1024; size++) {
        released=0;
        if (size) payload[size-1]=random_word()>>24;
        ((Feed)0x4d260)(size ? payload : 0,size);
        CHECK(released==(size ? 2u : 1u));
    }
    CHECK(writes==1025);
    print("serial thread, short read, events, 1025 send lengths and release order OK\ndone\n");
    for (;;) {}
}
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n b test\n");

/* ARM differential probe. Only emulated RAM and peripheral edges are used. */
#include <stdint.h>
#define REG8(a) (*(volatile uint8_t *)(a))
#define REG16(a) (*(volatile uint16_t *)(a))
#define CHECK(x) do { if (!(x)) { print("FAIL " #x "\n"); for (;;) {} } } while (0)
static void print(const char *s)
{
    while (*s) *(volatile unsigned *)0x101f1000=*s++;
}
static unsigned selected, reads, outputs, lookups, no_memory, marker, saved_length;
static uint8_t frame[12];
static unsigned hash=2166136261u;
static void record(unsigned v) { hash=(hash^v)*16777619u; }

int flash_mock(uint8_t *dst,unsigned size,unsigned addr)
{
    if (reads<2) CHECK(size==8 && addr==(reads ? 0x10048u : 0x10024u));
    else CHECK(size==256 && addr==0x10f00-(reads-2)*256 && addr>=0x10100);
    reads++;
    record(addr);
    for (unsigned i=0;i<size;i++) dst[i]=0xff;
    if (addr==selected) dst[marker]=0;
    return 0;
}

void setting_mock(const char *name,uint8_t *dst,unsigned size,unsigned *actual)
{
    CHECK((uintptr_t)name==0xd2417 && size==96);
    lookups++;
    for (unsigned j=0;j<saved_length;j++) dst[j]=0xff;
    *actual=saved_length;
}

void *allocate_mock(unsigned size)
{
    CHECK(size==12);
    return no_memory ? 0 : frame;
}

void output_mock(uint8_t *buffer,unsigned size)
{
    CHECK(size==12 && buffer==frame);
    outputs++;
    for (unsigned j=0;j<size;j++) record(buffer[j]);
}

void unexpected(void) { CHECK(0); }

static void exercise(unsigned page,unsigned position,unsigned allocation_fails)
{
    REG8(0x411c30)=0;
    REG16(0x417958)=0;
    selected=page;
    marker=position;
    reads=outputs=lookups=0;
    no_memory=allocation_fails;
    saved_length=allocation_fails ? 96 : 0;
    for (unsigned pass=0;pass<2;pass++) {
        CHECK(((int (*)(void))0x3f1c8)()==0);
        CHECK(REG8(0x411c30)==1 && REG16(0x417958)==1);
        CHECK(reads==(page ? 3+(0x10f00-page)/256 : 17));
        CHECK(lookups==1 && outputs==1-no_memory);
        for (unsigned i=0;i<96;i++) {
            unsigned expected=page ? (i==marker ? 0 : 255) : (saved_length ? 255 : 0);
            CHECK(REG8(0x4224ec+i)==expected);
        }
    }
}

void test(void)
{
    for (unsigned i=0;i<0x11bd0;i++) REG8(0x400020+i)=REG8(0x15bbf8+i);
    for (unsigned fail=0;fail<2;fail++) {
        exercise(0,0,fail);
        for (unsigned page=0x10100;page<0x11000;page+=256) {
            exercise(page,0,fail);
            exercise(page,95,fail);
            exercise(page,96,fail);
            exercise(page,255,fail);
        }
    }
    print("122 startup record cases, repeated calls and allocation failure OK ");
    for (int i=28;i>=0;i-=4) *(volatile unsigned *)0x101f1000="0123456789abcdef"[(hash>>i)&15];
    print("\ndone\n");
    for (;;) {}
}
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n b test\n");

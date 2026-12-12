#include "commands.h"

#define AT(type, addr) (*(type volatile *)(addr))
#define BYTE(addr) AT(uint8_t, addr)
#define WORD(addr) AT(uint32_t, addr)
#define CHECK(x) do { if (!(x)) { print("FAIL " #x "\n"); for (;;) {} } } while (0)
static void print(const char *s)
{
    while (*s)
        WORD(0x101f1000) = *s++;
}

static uint8_t msg[1040] __attribute__((aligned(4)));
static unsigned calls, released;
static struct { uintptr_t fn, a, b; } log_calls[2];

void observed(uintptr_t a, uintptr_t b, uintptr_t link)
{
    CHECK(calls < 2);
    /* Recover the actual BL target from an unmodified copy of the image. */
    unsigned pc = link - 4;
    uint32_t op = WORD(0x500000 + pc - 0x10000);
    CHECK(op >> 24 == 0xeb);
    log_calls[calls].fn = pc + 8 + ((int32_t)(op << 8) >> 6);
    log_calls[calls].a = a;
    log_calls[calls++].b = b;
}

__asm__(".global intercept\nintercept:\n mov r2, lr\n b observed\n");
static unsigned expected;
static void compare(uintptr_t fn, uintptr_t a, uintptr_t b)
{
    CHECK(expected < calls && log_calls[expected].fn == fn);
    if (fn != 0x33844 && fn != 0x2e058 && fn != 0x2fd70)
        CHECK(a == log_calls[expected].a);
    if (fn == 0x29510 || fn == 0x3071c)
        CHECK(b == log_calls[expected].b);
    expected++;
}

void free_packet(void *p)
{
    CHECK(p == msg);
    released++;
}

static void commands(void)
{
    BYTE(0x411bfc) = 1;
    msg[0] = 0x68;
    for (unsigned i = 0; i < 2048; i++) {
        CommandFlags flags = {(i >> 8) & 1, (i >> 9) & 1, i >> 10};
        BYTE(0x411bf1) = flags.started;
        BYTE(0x42202e) = flags.option;
        BYTE(0x411bf6) = flags.busy;
        AT(uint16_t, 0x4179a0) = 1;
        calls = released = expected = 0;
        unsigned size = i % 1025;
        msg[1] = i;
        msg[6] = size >> 8;
        msg[7] = size;
        msg[8 + size] = 0x10;
        ((void (*)(void *))0x3f648)(msg);
        CHECK(released == 1 && AT(uint16_t, 0x4179a0) == 0);
        dispatch_standard(msg, &flags, compare);
        CHECK(expected == calls);
        CHECK(flags.started == BYTE(0x411bf1) && flags.option == BYTE(0x42202e));
    }
    print("2048 standard command routes OK\n");
}

static unsigned kind, bytes, seen;
void envelope(unsigned type, void *data, unsigned length)
{
    CHECK(data == msg && kind == type && bytes == length);
    seen++;
}

void envelopes(void)
{
    for (unsigned i = 0; i <= 1024; i++) {
        for (int j = 0; j < 3; j++) {
            msg[0] = j == 2 ? 0x12 : 0x68;
            msg[6] = i >> 8;
            msg[7] = i;
            msg[8] = i;
            msg[9] = i >> 8;
            msg[8 + i] = j ? 0 : 0x10;
            kind = j ? i >> 8 | (i & 255) << 8 : 0;
            bytes = j ? 12u + msg[8] + 256 * msg[9] : i + 9;
            ((void (*)(void *))0x3f648)(msg);
        }
    }
    CHECK(seen == 3075);
    print("3075 envelope cases OK\ndone\n");
    for (;;) {}
}

static uint32_t capture[4];
static int16_t source[480], ring[2880], out[2880];
static unsigned signals, rounds, ready;
static unsigned posts, alloc_bytes, payload_length, message_id;
static uint16_t buffer[520];
static uint8_t parameters[6], *expected_data=msg+8;

void queue_post(unsigned id, uint16_t *m, unsigned n, void *queue)
{
    CHECK(id == message_id && (uintptr_t)queue == 0x475000);
    CHECK(m == buffer && alloc_bytes == n && n == payload_length + 12);
    CHECK(m[0] == 0x300 && m[1] == 0x400 && m[2] == 2);
    CHECK(m[3] == id && m[4] == payload_length);
    uint8_t *bytes = (uint8_t *)m;
    for (unsigned j = 0; j < payload_length; j++)
        CHECK(bytes[10+j] == expected_data[j]);
    CHECK(bytes[n-1] == 255 && bytes[n-2] == 255 && bytes[n] == 0xa5);
    posts++;
}

static void channel_commands(void)
{
    const unsigned slots=0x42591e + 10052;
    const unsigned records=0x42591e + 10852;
    unsigned before=posts;
    for (unsigned j=0;j<256;j++) {
        BYTE(records+j*67)=j;
        BYTE(records+j*67+1)=0x45;
    }
    expected_data=parameters;
    for (unsigned i=0;i<256;i++) {
        unsigned slot=i>=1 && i<=16 ? i : 1;
        AT(uint16_t,slots+2*slot)=0x4500+i;
        msg[8]=i;
        message_id=0x1111;
        payload_length=6;
        parameters[0]=parameters[1]=parameters[5]=0;
        parameters[2]=slot;
        parameters[3]=255;
        parameters[4]=i;
        ((void (*)(void *))0x29614)(msg);
        CHECK(msg[8]==slot);
        msg[8]=i;
        message_id=0x12dc;
        payload_length=2;
        parameters[0]=i;
        parameters[1]=0;
        ((void (*)(void *))0x29b40)(msg);
        message_id=0x111b;
        parameters[0]=i==1 ? 1 : 255;
        parameters[1]=255;
        ((void (*)(void *))0x29bd4)(msg);
        message_id=0x127b;
        payload_length=1;
        parameters[0]=i;
        ((void (*)(void *))0x29c8c)(msg);
    }
    msg[8]=2;
    payload_length=6;
    message_id=0x1111;
    parameters[0]=parameters[1]=parameters[4]=0;
    parameters[2]=2;
    AT(uint16_t,slots+4)=0x4699;
    ((void (*)(void *))0x29614)(msg);
    AT(uint16_t,slots+4)=0x4599;
    BYTE(records+67)=0x99;
    parameters[4]=1;
    ((void (*)(void *))0x29614)(msg);
    CHECK(posts==before+1026);
    expected_data=msg+8;
    print("1026 channel selection, monitor, mode and power save messages OK\n");
}

static void messages(void)
{
    WORD(0x42eb04) = 0x475000;
    message_id = 0x126c;
    ((void (*)(unsigned))0x2d39c)(message_id);
    CHECK(posts == 1);
    for (unsigned j = 0; j < 1024; j++)
        msg[8+j] = j * 17;
    for (unsigned i = 0; i <= 1024; i++) {
        msg[6] = i >> 8;
        msg[7] = i;
        payload_length = i;
        message_id = 0x12f5 + i;
        ((void (*)(void *, unsigned))0x3071c)(msg, message_id);
    }
    CHECK(posts == 1026);
    print("1026 queue messages, headers, payloads and trailers OK\n");
}
void *frame_alloc(unsigned n)
{
    if (n < sizeof buffer) {
        alloc_bytes = n;
        for (unsigned i = 0; i <= n; i++)
            ((uint8_t *)buffer)[i] = 0xa5;
        return buffer;
    }
    CHECK(n == sizeof out);
    return out;
}

void give(void *s)
{
    CHECK((uintptr_t)s == 0x4224cc);
    signals++;
}

static void push(unsigned i)
{
    WORD(0x420a5c) = 100 + i;
    for (unsigned j = 0; j < 480; j++)
        source[j] = i * 480 + j;
    ((void (*)(void *))0x3e71c)(source);
}

static void frames(void)
{
    WORD(0x422c70) = (uintptr_t)capture;
    WORD(0x411c00) = (uintptr_t)ring;
    int (*take)(void *, uint32_t *) = (void *)0x3e840;
    uint32_t stamp = 0;
    CHECK(take(out, &stamp) == -1);
    for (unsigned i = 0; i < 36; i++) {
        push(i);
        CHECK(signals == (i + 1) / 3 && capture[2] == i + 1);
        if (i % 3 == 2) {
            CHECK(!take(out, &stamp) && stamp == i + 100);
            for (unsigned j = 0; j < 1440; j++)
                CHECK(out[j] == (int16_t)((i - 2) * 480 + j));
            CHECK(take(out, &stamp) == -1);
        }
    }
    for (unsigned i = 0; i < 6; i++) {
        BYTE(0x411bff) = i / 3 + 1;
        push(36 + i);
        CHECK(ring[i * 480] == (int16_t)((i % 3 ? 36 : 30) + i) * 480);
    }
    BYTE(0x411bff) = 0;
    print("double buffering, busy halves and duplicate timestamps OK\n");
}

void complete(void) { ready++; }

void wait_frame(void *s, int timeout)
{
    CHECK((uintptr_t)s == 0x4224cc && timeout == -1);
    if (rounds == 5) {
        CHECK(ready == 1 && capture[3] == 144);
        CHECK(AT(uint16_t, 0x422c28) == 720);
        for (unsigned i = 0; i < 3; i++)
            for (unsigned j = 0; j < 240; j++)
                CHECK(out[480*i+j] == (int16_t)((42+i)*480+2*j));
        print("mode gates, sample compaction, three filter blocks OK\ndone\n");
        for (;;) {}
    }
    CHECK(!ready);
    static const int modes[] = {0, 2, 5, 1, 1};
    AT(int16_t, 0x4176ac) = modes[rounds];
    AT(uint16_t, 0x422c4e) = rounds != 3;
    rounds++;
}

void test(void)
{
    if (WORD(0x33974) >> 24 == 0xea)
        envelopes();
    commands();
    messages();
    channel_commands();
    frames();
    for (unsigned i = 42; i < 45; i++)
        push(i);
    ((void (*)(void))0x3e904)();
    CHECK(0);
}

__asm__(".global _start\n_start:\n ldr sp, =0x780000\n b test\n");

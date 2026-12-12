#include "machine.h"
#include "receive.h"
#include "voice.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t memory[0xa00000];
static Cpu cpu = {.memory = memory, .size = sizeof memory, .cpsr = 0xd3};
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d %s site=%x pc=%x stop=%u detail=%x\n", \
    __LINE__, #x, cpu.site, cpu.pc, cpu.stop, cpu.detail); exit(1); } } while (0)

static U invoke(U pc, U a, U b, U c, U d)
{
    cpu.r[0] = a; cpu.r[1] = b; cpu.r[2] = c; cpu.r[3] = d;
    cpu.pc = pc;
    cpu.r[13] = 0x600000;
    cpu.r[14] = 0x8000;
    run_until(&cpu, 0x8000, 5000000);
    CHECK(!cpu.stop && cpu.r[13] == 0x600000);
    return cpu.r[0];
}

static U random_word(void)
{
    static U seed = 0x12345678;
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static void control_flow(void)
{
    /* Reset stack fill loop. Stop at a local branch target, in the
     * middle of a straight line and on a failed memory transfer. */
    uint8_t bytes[8]={0};
    Cpu t={.pc=0x10070,.memory=bytes,.size=sizeof bytes};
    t.r[1]=8;
    t.r[2]=0x12345678;
    run_until(&t,0x10080,4);
    CHECK(t.stop==STEP_LIMIT && t.pc==0x10070 && t.r[0]==4);
    CHECK(bytes[0]==0x78 && !bytes[4]);
    t.stop=0;
    run_until(&t,0x10078,2);
    CHECK(!t.stop && t.pc==0x10078 && t.r[0]==4 && bytes[4]==0x78);
    execute_one(&t);
    CHECK(t.pc==0x1007c && t.r[0]==8);
    execute_one(&t);
    CHECK(t.pc==0x10070);
    run_until(&t,0x10080,4);
    CHECK(!t.stop && t.pc==0x10080);
    t.r[1]=12;
    t.pc=0x10070;
    run_until(&t,0x10080,8);
    CHECK(t.stop==BAD_ADDRESS && t.site==0x10074 && t.r[0]==8);
    puts("local branch, exact step budget, breakpoint and failed store OK");
}

static void startup(void)
{
    load_constants(&cpu);
    CHECK(!cpu.stop);
    memset(memory+0x400020, 0xa5, 0x438838-0x400020);
    cpu.pc = 0x10000;
    run_until(&cpu, 0x9e5c8, 1000000);
    CHECK(!cpu.stop && cpu.pc == 0x9e5c8);
    CHECK(cpu.r[13] == 0x411360 && (cpu.cpsr & 31) == 0x13);
    CHECK(!memcmp(memory+0x400020, memory+0x15bbf8, 0x11bd0));
    for (U i = 0x411bf0; i < 0x438838; i++)
        CHECK(memory[i] == 0);
    puts("reset through system_entry, stacked CPU modes, data and BSS OK");
}

static void audio(void)
{
    const U ptr = 0x500000;
    for (int i = 0; i < 1024; i++)
        memory[ptr+i] = random_word();
    for (int n = 0; n <= 1024; n++)
        CHECK(invoke(0x33750, ptr, n, 0, 0) == frame_checksum(memory + ptr, n));
    for (int n = 1; n <= 240; n++) {
        int sum = 0;
        int16_t buf[240];
        for (int i = 0; i < n; i++) {
            buf[i] = random_word();
            sum += buf[i];
        }
        memcpy(memory+ptr, buf, n * 2);
        CHECK((int32_t)invoke(0x3f698, ptr, n, 0, 0) == sum / n);
        invoke(0x3f6d0, ptr, n, 0, 0);
        for (int i = 0; i < n; i++)
            CHECK(read_mem(&cpu, ptr + 2*i, 2) == (uint16_t)(buf[i] - sum/n));
    }
    puts("1025 checksums and 240 audio blocks OK");
}

static void filter(void)
{
    int16_t a[16+BLOCK] = {0}, b[64+BLOCK] = {0}, ring[RING] = {0};
    int16_t taps17[17], taps65[65], input[BLOCK];
    memcpy(taps17, memory+0x401044, sizeof taps17);
    memcpy(taps65, memory+0xd287c, sizeof taps65);
    RxState state = {a,b,ring,0};
    for (unsigned i = 0; i < 20; i++) {
        memory[0x4176c2] = (i/2)%5;
        memory[0x41765e] = i & 1;
        for (unsigned j = 0; j < BLOCK; j++)
            input[j] = random_word() & (i < 10 ? 4095 : 65535);
        memcpy(memory+0x500000, input, sizeof input);
        invoke(0x5079c, 0x500000, 0, 0, 0);
        filter_block(&state, input, (i/2)%5, i & 1, taps17, taps65);
        CHECK(read_mem(&cpu, 0x419fca, 2) == state.write);
        CHECK(!memcmp(memory+0x418ee8, ring, sizeof ring));
    }
    puts("4800 filtered samples with ring wrap OK");
}

static void sync_cases(void)
{
    const Wide words[] = {0x7f7d5dd57dfdULL, 0x755fd7df75f7ULL,
                          0x5d577f7757ffULL, 0x7dffd5f55d5fULL};
    const unsigned modes[] = {1,2,4,5};
    unsigned hits = 0;
    for (unsigned i = 0; i < 256; i++) {
        int16_t samples[SYNC_SAMPLES] = {0}, polarity = -1;
        for (unsigned j = 0; j < 120; j++) {
            int sign = (words[i%4] >> (47-2*(j/5))) & 1 ? -1 : 1;
            samples[i%61+j] = (i & 4 ? 400 : -400) * sign;
        }
        unsigned mode = modes[(i+(i%7 == 0))%4];
        memcpy(memory+0x500000, samples, sizeof samples);
        write_mem(&cpu, 0x501000, 0xffff, 2);
        int result = detect_sync(samples, mode, &polarity);
        CHECK((int32_t)invoke(0x52ac8, 0x500000, mode, 0x501000, 0) == result);
        CHECK((int16_t)read_mem(&cpu, 0x501000, 2) == polarity);
        hits += polarity != 0;
    }
    CHECK(hits && hits < 256);
    puts("256 synchronization cases OK");
}

static void heap(void)
{
    U h = 0x4204e4;
    memcpy(memory+0x500000, "heap", 5);
    CHECK(!invoke(0xa0468, h, 0x500000, 0x470000, 8192));
    U p = invoke(0xa053c, h, 100, 0, 0);
    CHECK(p == 0x470018);
    memory[p] = 42;
    U q = invoke(0xa053c, h, 52, 0, 0);
    U moved = invoke(0xa078c, h, p, 408, 0);
    CHECK(moved && moved != p && memory[moved] == 42);
    invoke(0xa06a4, q, 0, 0, 0);
    invoke(0xa06a4, moved, 0, 0, 0);
    CHECK(read_mem(&cpu, h+28, 4) == 8144);
    puts("heap split, resize, copy and coalesce OK");
}

static void voice(void)
{
    VoiceBlock tx,rx;
    const U src=0x550000, encoded=0x550100, decoded=0x550200, input=0x550300;
    const U tx_state=0x551000, rx_state=0x551100;
    CHECK(invoke(0x26cc8,tx_state,1,0,0)==(U)voice_init(&tx,1));
    CHECK(invoke(0x26cc8,rx_state,1,0,0)==(U)voice_init(&rx,1));
    for (unsigned i=0; i<256; i++) {
        unsigned width=1+i%7, mode=i/7%7, flags=i%41==0 ? 4 : 0;
        uint16_t bits[49], wire[72], data[49];
        int16_t soft[72];
        for (unsigned j=0; j<49; j++) bits[j]=random_word()&1;
        memcpy(memory+src,bits,sizeof bits);
        CHECK(invoke(0x26cf0,encoded,src,mode,tx_state)==(U)voice_encode(wire,bits,mode,&tx));
        CHECK(!memcmp(memory+encoded,wire,sizeof wire));
        CHECK(!memcmp(memory+tx_state,&tx,sizeof tx));
        for (unsigned j=0; j<72; j++) {
            unsigned level=(1<<width)-1;
            soft[j]=i%3 ? random_word()&level : wire[j]*level;
        }
        memset(data,0x55,sizeof data);
        memcpy(memory+input,soft,sizeof soft);
        memcpy(memory+decoded,data,sizeof data);
        write_mem(&cpu,0x600000,flags,4);
        write_mem(&cpu,0x600004,rx_state,4);
        CHECK(invoke(0x26370,decoded,mode,input,width)==(U)voice_decode(data,mode,soft,width,flags,&rx));
        CHECK(!memcmp(memory+decoded,data,sizeof data));
        CHECK(!memcmp(memory+rx_state,&rx,sizeof rx));
    }
    puts("256 lifted voice blocks, output and state OK");
}

int main(void)
{
    control_flow();
    startup();
    cpu.model_cp15 = 1;
    invoke(0x109c0, 0, 0, 0, 0);
    CHECK(cpu.c9 == 0x10000 && cpu.control == 0x2000);
    invoke(0x109d8, 0, 0, 0, 0);
    CHECK(cpu.control == 0x2002);
    invoke(0x109e8, 0, 0, 0, 0);
    CHECK(cpu.control == 0x2000);
    audio();
    filter();
    sync_cases();
    heap();
    voice();
    return 0;
}

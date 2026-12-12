/* Offline ARM926 test for the FM100B 1.2.0.32 application only.
 * The local image is loaded separately by QEMU at its virtual address. */
#include <stdint.h>

static void output(const char *s)
{
    while (*s)
        *(volatile uint32_t *)0x101f1000 = *s++;
}

static void number(int n)
{
    if (n < 0) {
        output("-");
        n = -n;
    }
    if (n >= 10)
        number(n / 10);
    char s[2] = {'0' + n % 10, 0};
    output(s);
}

static void probe(unsigned mode, uint64_t word, int phase, int sign)
{
    int16_t samples[360];
    for (int k = 0; k < 360; k++) samples[k] = 0;
    int16_t polarity = -1;
    for (unsigned i = 0; i < 24; i++) {
        int level = (word >> (47 - 2*i)) & 1 ? -80 : 80;
        for (unsigned j = 0; j < 5; j++)
            samples[phase + i*5 + j] = level * sign;
    }
    typedef int (*Detector)(int16_t *, unsigned, int16_t *);
    int result = ((Detector)0x52ac8)(samples, mode, &polarity);
    output(" ");
    number(result);
    output("/");
    number(polarity);
}

void test(void)
{
    for (unsigned i = 0; i < 0x11bd0; i += 4)
        *(volatile uint32_t *)(0x400020+i) = *(volatile uint32_t *)(0x15bbf8+i);
    const uint64_t words[] = {0x7f7d5dd57dfdULL, 0x755fd7df75f7ULL,
                              0x5d577f7757ffULL, 0x7dffd5f55d5fULL};
    const unsigned modes[] = {1, 2, 4, 5};
    output("mode MS BS direct1 direct2 inverse shifted flat\n");
    for (unsigned i = 0; i < 4; i++) {
        number(modes[i]);
        for (unsigned j = 0; j < 4; j++)
            probe(modes[i], words[j], 15, 1);
        probe(modes[i], words[i], 15, -1);
        probe(modes[i], words[i], 40, 1);
        probe(modes[i], 0, 15, 1);
        output("\n");
    }
    /* Change only the emulated RAM copy of the MS reference and its two
     * phase-estimator index lists. Keep the detector instructions unchanged. */
    const uint64_t synthetic = 0xdf5d77fd55dfULL;
    output("synthetic before/after, original after");
    probe(1, synthetic, 15, 1);
    unsigned pos = 0, neg = 0;
    for (unsigned i = 0; i < 24; i++) {
        int negative = (synthetic >> (47 - 2*i)) & 1;
        ((volatile int16_t *)0x40108e)[i] = negative ? -1 : 1;
        if (negative)
            ((volatile int16_t *)0x401304)[neg++] = i;
        else
            ((volatile int16_t *)0x40134c)[pos++] = i;
    }
    probe(1, synthetic, 15, 1);
    probe(1, words[0], 15, 1);
    output("\n");
    typedef void (*Filter)(int16_t *);
    int16_t input[240];
    *(volatile uint8_t *)0x4176c2 = 0;
    *(volatile uint8_t *)0x41765e = 0;
    /* Each group consumes five 240-sample windows. The quiet margins
     * isolate the next group, while the original circular index wraps. */
    for (int trial = 0; trial < 64; trial++) {
        int start = *(volatile int16_t *)0x419fca;
        for (int block = 0; block < 5; block++) {
            for (int j = 0; j < 240; j++)
                input[j] = ((volatile int16_t *)0x500000)[trial * 1200 + block * 240 + j];
            ((Filter)0x5079c)(input);
        }
        output("filtered");
        for (int i = 0; i < 1200; i++) {
            output(" ");
            number(((volatile int16_t *)0x418ee8)[(start + i) % 2160]);
        }
        output("\n");
    }
    output("done\n");
    for (;;) {}
}

__asm__(".global _start\n_start:\n ldr sp, =0x600000\n b test\n");

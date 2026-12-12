/* Independent C model for ARM926 receive routines. Narrowing and arithmetic
 * shifts below follow the original signed ARM fixed-point operations. */
#include "receive.h"

uint16_t frame_checksum(const uint8_t *data, uint16_t size)
{
    uint32_t sum = 0;
    while (size >= 2) {
        sum += (data[0] << 8) | data[1];
        data += 2;
        size -= 2;
    }
    if (size)
        sum += data[0] << 8;
    while (sum >> 16)
        sum = (sum >> 16) + (sum & 0xffff);
    return (uint16_t)~sum;
}

/* Both kernels retain taps-1 prior samples. Accumulate modulo 2^32, then
 * truncate Q15 or Q14 and saturate, in that order. */
static int16_t fir(const int16_t *input, const int16_t *weights, unsigned taps)
{
    uint32_t sum = 0;
    for (unsigned i = 0; i < taps; i++)
        sum += (uint32_t)(input[i] * weights[i]);
    int32_t y = (int32_t)sum >> (taps == 17 ? 15 : 14);
    return y > INT16_MAX ? INT16_MAX : y < INT16_MIN ? INT16_MIN : (int16_t)y;
}

void filter_block(RxState *state, const int16_t input[BLOCK], unsigned mode, bool invert,
                  const int16_t taps17[17], const int16_t taps65[65])
{
    int bias = mode == 0 || mode == 2 || mode == 3 ? 1600 : 2500;
    for (unsigned i = 0; i < BLOCK; i++) {
        int centered = input[i] - bias;
        state->first[16+i] = (int16_t)(invert ? -centered : centered);
        state->second[64+i] = fir(state->first+i, taps17, 17);
        state->ring[state->write] = fir(state->second+i, taps65, 65);
        if (++state->write == RING)
            state->write = 0;
    }
    for (unsigned i = 0; i < 16; i++)
        state->first[i] = state->first[BLOCK+i];
    for (unsigned i = 0; i < 64; i++)
        state->second[i] = state->second[BLOCK+i];
}

/* ETSI TS 102 361-1 table 9.2. Only the high bit of each dibit
 * distinguishes the two extreme levels used for voice sync. */
static void sync_groups(uint8_t group[24], unsigned mode)
{
#ifdef FM100_PORT
    /* Follow the active module's sign tables, including emulated RAM edits. */
    const int16_t *signs;
    switch (mode) {
    case 1: signs = (const int16_t *)0x40108e; break;
    case 4: signs = (const int16_t *)0x40115a; break;
    case 5: signs = (const int16_t *)0x40118a; break;
    default: signs = (const int16_t *)0x400d88; break;
    }
    for (unsigned i = 0; i < 24; i++)
        group[i] = signs[i] < 0;
#else
    uint64_t word;
    switch (mode) {
    case 1: word = 0x7f7d5dd57dfdULL; break;
    case 4: word = 0x5d577f7757ffULL; break;
    case 5: word = 0x7dffd5f55d5fULL; break;
    default: word = 0x755fd7df75f7ULL; break;
    }
    for (unsigned i = 0; i < 24; i++)
        group[i] = (word >> (47 - 2*i)) & 1;
#endif
}

static int center(const int16_t *samples, int sum)
{
    for (unsigned i = 0; i < 24; i++)
        sum += samples[i * 5];
    return (((int16_t)sum >> 5) * 1365) >> 10;
}

static int phase_error(const int16_t *samples, const uint8_t group[24])
{
    int offset = center(samples, 0);
    int sum[2] = {0, 0};
    for (unsigned i = 0; i < 24; i++)
        sum[group[i]] += samples[i*5] - offset;
    for (unsigned i = 0; i < 2; i++)
        sum[i] = ((int16_t)sum[i] * 683) >> 13;
    int score = 0;
    for (unsigned i = 0; i < 24; i++) {
        int16_t d = (int16_t)(samples[i*5] - offset - sum[group[i]]);
        score += (int16_t)(d < 0 ? -d : d) >> 1;
    }
    return (int16_t)score;
}

int detect_sync(const int16_t samples[SYNC_SAMPLES], unsigned mode, int16_t *polarity)
{
    uint8_t group[24];
    sync_groups(group, mode);
    /* The ARM loop at 0x52eac resumes at 0x52b80, carrying the last
     * signed correlation into the next window's DC sum in r1. */
    int carry = 0;
    *polarity = 0;
    for (int start = 0; start < 60; start++) {
        const int16_t *window = samples + start;
        int offset = center(window, carry);
        int correlation = 0;
        uint32_t energy = 0;
        for (unsigned i = 0; i < 24; i++) {
            int value = (int16_t)(window[5*i] - offset) >> 3;
            correlation += group[i] ? -value : value;
            energy += value * value;
        }
        carry = (int16_t)correlation;
        uint32_t power = (uint32_t)correlation * (uint32_t)correlation;
        if (((int32_t)(18u * energy) >> 5) >= ((int32_t)power >> 5))
            continue;
        *polarity = (int16_t)correlation > 0 ? 1 : 2;
        int best = 0, score = phase_error(window, group);
        for (int phase = 1; phase < 5; phase++) {
            int next = phase_error(window+phase, group);
            if (next < score) {
                score = next;
                best = phase;
            }
        }
        return start + best - 30;
    }
    return 0;
}

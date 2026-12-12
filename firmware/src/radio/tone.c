#include "tone.h"
#include "bk4819.h"

bool radio_tone_valid(RadioTone tone)
{
    switch (tone.kind) {
    case TONE_NONE: return true;
    case TONE_CTCSS: return tone.value >= 600 && tone.value <= 2600;
    case TONE_DCS:
    case TONE_DCS_REVERSE: return tone.value > 0 && tone.value <= 0777;
    }
    return false;
}

bool radio_tone_matches(RadioTone tone, uint16_t status)
{
    /* Stock 0x080038D0 gives priority to the invalid/tail bit and CTCSS. */
    if (tone.kind == TONE_NONE) {
        return true;
    }
    if (status & BK_TONE_INVALID) {
        return false;
    }
    if (tone.kind == TONE_CTCSS) {
        return (status & BK_CTCSS_FOUND) != 0 && (status & BK_CTCSS_TYPE_MASK) == 0;
    }
    if (status & BK_CTCSS_FOUND) {
        return false;
    }
    uint16_t polarity = status & BK_DCS_TYPE_MASK;
    return tone.kind == TONE_DCS ? (polarity & BK_DCS_NORMAL) != 0 :
           tone.kind == TONE_DCS_REVERSE && polarity == BK_DCS_REVERSE;
}

static uint32_t reverse_bits(uint32_t value, unsigned width)
{
    uint32_t reversed = 0;
    for (unsigned i = 0; i < width; ++i) {
        reversed = (reversed << 1) | (value & 1u);
        value >>= 1;
    }
    return reversed;
}

uint32_t radio_tone_dcs_word(RadioTone tone)
{
    /* 0x08008DE8 and 0x08008E14 form the BK4819's 23-bit Golay word. */
    uint32_t data = tone.alternate_word ? ((tone.value ^ 0x28u) + 0xa00u) : tone.value + 0x800u;
    data = reverse_bits(data, 12) << 11;
    uint32_t parity = data;
    for (int bit = 22; bit >= 11; --bit) {
        if (parity & (1u << bit)) {
            parity ^= 0xae3u << (bit - 11);
        }
    }
    uint32_t word = reverse_bits(data | parity, 23);
    return tone.alternate_word ? word ^ 0x200u : word;
}

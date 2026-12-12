#pragma once
#include <stdint.h>

/* Native builds use only selected numeric tables, extracted locally.
 * The ARM experiment retains the module's existing addresses. */
#ifdef NATIVE_VOICE
extern const int16_t voice_gain_curve[4], voice_wave[514];
extern const uint16_t voice_parity_masks[12];
extern const uint8_t byte_weight[256], voice_payload_bits[7];
extern const int16_t voice_puncture_positions[6], voice_sync[5], voice_fallback[4];
#else
#define voice_gain_curve (*(const int16_t *volatile *)0x411574)
#define voice_wave (*(const int16_t *volatile *)0x411568)
#define voice_parity_masks ((const uint16_t *)0xd1714)
#define byte_weight ((const uint8_t *)0xc1034)
#define voice_payload_bits ((const uint8_t *)0xc148c)
#define voice_puncture_positions ((const int16_t *)0xd172c)
#define voice_sync ((const int16_t *)0xd1738)
#define voice_fallback ((const int16_t *)0xd1744)
#endif

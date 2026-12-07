#ifndef RADIO_TONE_H
#define RADIO_TONE_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { TONE_NONE, TONE_CTCSS, TONE_DCS, TONE_DCS_REVERSE } ToneKind;

typedef struct {
    uint16_t value;
    ToneKind kind;
    bool alternate_word;
} RadioTone;

bool radio_tone_valid(RadioTone tone);
bool radio_tone_matches(RadioTone tone, uint16_t status);
uint32_t radio_tone_dcs_word(RadioTone tone);

#endif

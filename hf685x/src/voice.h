#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct {
    int32_t distances[7], distance;
    int16_t error_average, errors[7], error_count, status;
    int16_t total, payload, parity, groups[4], enabled;
} VoiceBlock;
_Static_assert(sizeof(VoiceBlock)==68 && offsetof(VoiceBlock,total)==52, "voice layout");

int voice_decode(uint16_t *,int,const int16_t *,int,int,VoiceBlock *);

int voice_init(VoiceBlock *,int);
int voice_encode(uint16_t *,const uint16_t *,unsigned,VoiceBlock *);
int voice_reference(uint16_t *,int,int);
int voice_report(VoiceBlock *,const VoiceBlock *);
int voice_enabled(const VoiceBlock *);

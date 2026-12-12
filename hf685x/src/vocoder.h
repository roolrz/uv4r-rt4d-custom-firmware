#ifndef FM100_VOCODER_H
#define FM100_VOCODER_H

#include "voice.h"

/* FM100B 1.2.0.32 ARM ABI inferred from the original call sites.
 * Caller supplies aligned, writable state and the initialized firmware RAM.
 * Context sizes are bytes, unlike the codec's size routines (halfwords). */
enum { ENCODER_BYTES=2928*2, DECODER_BYTES=1014*2 };
int encoder_init(uint8_t *state,int profile,int reset);
int decoder_init(uint8_t *state,int profile);
int codec_encode(uint16_t *bits,unsigned argument,const uint16_t *samples,int count,
                 int16_t flags,int16_t phase,int16_t gain,uint8_t *state);
int codec_decode(int16_t *pcm,int count,const uint16_t *bits,unsigned argument,
                 int16_t flags,int16_t phase,uint8_t *state);
void codec_report(uint8_t *state,const VoiceBlock *report);
#endif

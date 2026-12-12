#ifndef RADIO_HF_TRACE_H
#define RADIO_HF_TRACE_H

#include "hf6853.h"

typedef struct {
    uint32_t ms;
    uint16_t size;
    bool outgoing;
    uint8_t bytes[HF6853_FRAME_OVERHEAD + HF6853_MAX_PAYLOAD];
} HfTraceFrame;

/* The radio task produces frames. The console drains them independently. */
void hf_trace_record(bool outgoing, const uint8_t *frame, size_t size);
bool hf_trace_read(HfTraceFrame *frame);
void hf_trace_clear(void);
uint32_t hf_trace_losses(void);

#endif

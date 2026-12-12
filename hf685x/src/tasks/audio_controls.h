#ifndef FM100_AUDIO_CONTROLS_H
#define FM100_AUDIO_CONTROLS_H
#include "router.h"

/* All register values are shadows. No host or target I/O. */
typedef struct {
    uint32_t reserved[2],cursor[2],buffer[30];
    uint32_t input_rate,output_rate,format,unknown,length,padding[3],input,output;
} AudioStream;
typedef struct {
    AudioStream stream;
    uint32_t position;
    uint8_t opened,finished,playing,submode;
    uint16_t gate[4],flags,aux_flags,mode;
    uint32_t output,rx_level,rx_gain,tx_level,tx_gain;
    uint8_t levels[22],preset[16][6],codec[14];
    uint8_t pending,blocked,phase,variant;
    const uint8_t *rx_table; /* 4 x 25, from 0xb8ee4 */
    const uint8_t *tx_table; /* 4 x 35, from 0xb8f48 */
} AudioControls;

int audio_control(AudioControls *,Service,unsigned entry,unsigned a,unsigned b);
#endif

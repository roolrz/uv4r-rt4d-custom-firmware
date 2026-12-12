#ifndef FM100_RADIO_CONTROLS_H
#define FM100_RADIO_CONTROLS_H
#include "router.h"

/* Shadow state and caller-provided register scripts. No device I/O. */
typedef struct {
    uint32_t tx,rx,flags,lock[2];
    uint16_t trim,common,extra,power,width,control,gain,started,digital;
    uint16_t registers[15],script[3][25][2];
    uint8_t variant,base,option;
} RadioControls;
int radio_control(RadioControls *,Service,unsigned entry,unsigned a,unsigned b);
#endif

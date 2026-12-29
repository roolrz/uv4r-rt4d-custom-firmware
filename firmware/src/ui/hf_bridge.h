#ifndef RADIO_HF_BRIDGE_H
#define RADIO_HF_BRIDGE_H

#include <stdbool.h>

/* Called only from the serial console after the service interlock is active. */
#ifdef HF_BRIDGE_LAB
void hf_bridge_lab(void);
#endif
void hf_bridge_read_only(const char *mode);
void hf_bridge_flash(bool local, bool neutral);

#endif

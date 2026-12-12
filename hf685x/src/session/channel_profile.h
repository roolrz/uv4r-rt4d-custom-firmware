#ifndef HF685X_CHANNEL_PROFILE_H
#define HF685X_CHANNEL_PROFILE_H
#include "codeplug.h"

typedef struct {
    BandList lower,upper; /* complete RAM tables at 0x42e1b3 and 0x42dcfe */
    uint8_t bytes[76];
    uint32_t group[64];
    unsigned group_count;
} ChannelProfile;
int apply_profile(ChannelProfile *,const Codeplug *,unsigned active,unsigned index,unsigned reverse);
#endif

#ifndef HF685X_CODEPLUG_H
#define HF685X_CODEPLUG_H
#include "controller.h"

/* HF685x runtime data relative to 0x42591e. Distinct from AT32 SPI flash. */
enum {
    CONTACT_BASE=1664, CONTACT_SIZE=22, CONTACT_COUNT=200,
    CHANNEL_BASE=10852, CHANNEL_SIZE=67, CHANNEL_COUNT=256,
    CONFIG_SIZE=CHANNEL_BASE+CHANNEL_SIZE*CHANNEL_COUNT
};
typedef struct {
    const uint8_t *config;
    size_t size;
    const uint8_t *ctcss; /* 51 little-endian halfwords */
    const uint8_t *dcs;   /* 104 little-endian words */
} Codeplug;
enum ChannelField {
    CHANNEL_ID=0, CHANNEL_MODE=1, CALL_PERMISSION=2, CHANNEL_POWER=6,
    CONTACT_NUMBER=17, FIRST_TONE=20, SECOND_TONE=22, CALL_OPTION=37
};
uint32_t channel_query(const Codeplug *,unsigned index,unsigned selector);
unsigned contact_index(const Codeplug *,unsigned ordinal);
unsigned selected_channel(unsigned scan,unsigned alternate,unsigned primary,
                          unsigned secondary,unsigned scanning);
int load_channel(Controller *,const Codeplug *,unsigned index);
/* A write description refers only to the caller's RAM copy. */
typedef struct { unsigned key,offset,length,flag; } ConfigBlock;
int edit_channel(uint8_t *config,size_t size,unsigned index,unsigned field,
                 uint32_t value,ConfigBlock *block);
int receive_group(const Codeplug *,unsigned index,uint32_t ids[64],unsigned *count);
typedef struct { const uint8_t *data; size_t size; } BandList;
int select_band_list(const Codeplug *,unsigned index,BandList lower,BandList upper,
                     uint32_t *out,size_t capacity);
#endif

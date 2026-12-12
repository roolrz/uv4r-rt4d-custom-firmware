#ifndef HF685X_KV40_H
#define HF685X_KV40_H
#include <stdint.h>

/* One reserved KV40 sector in the offline model. All addresses are offsets
 * in the caller's synthetic image. No device access is provided. */
typedef struct {
    void *context;
    uint32_t base,free_bytes,end;
    uint8_t state,collect,replacing;
    int (*write)(void *,uint32_t,const uint8_t *,uint32_t);
    uint8_t (*read_flag)(void *,uint32_t);
    void (*boundary)(void *,uint32_t,uint32_t);
    void (*cache)(void *,const char *,uint32_t);
    uint32_t (*reserve)(void *,uint32_t);
    uint32_t (*find)(void *,const char *);
} KvSector;

uint32_t kv_crc_step(uint32_t,const uint8_t *,unsigned);
int kv_append(KvSector *,const char *,const uint8_t *,uint32_t);
int kv_retire(KvSector *,const char *,uint32_t,int);
#endif

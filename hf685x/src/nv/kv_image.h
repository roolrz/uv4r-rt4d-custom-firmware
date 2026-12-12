#ifndef HF685X_KV_IMAGE_H
#define HF685X_KV_IMAGE_H
#include "kv40.h"
#include "nv.h"

/* Mutable RAM copy only. All addresses are relative to bytes[0]. */
typedef struct {
    uint8_t *bytes;
    uint32_t length,old;
    struct { uint32_t base,end; } bounds[4];
    struct { uint16_t tag,age; uint32_t pos; } keys[16];
    KvSector sector;
    NvStore store;
    unsigned recovering,failed_moves;
} KvImage;

typedef struct {
    const char *key;
    const uint8_t *value;
    uint32_t length; /* zero selects a NUL-terminated default */
} KvDefault;

int kv_image_recover(KvImage *,const KvDefault *,size_t);
int kv_image_open(KvImage *,uint8_t *,size_t,uint8_t *,size_t);
uint32_t kv_image_reserve(KvImage *,uint32_t);
void kv_image_collect(KvImage *);
#endif

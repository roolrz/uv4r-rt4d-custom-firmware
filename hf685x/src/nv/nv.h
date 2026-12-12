#ifndef HF685X_NV_H
#define HF685X_NV_H
#include <stdint.h>
#include <stddef.h>

/* Offline key/value model. The backend owns physical record layout and
 * serialization. All pointers, including scratch, refer to local buffers. */
typedef struct {
    void *context;
    int ready,collect;
    void (*lock)(void *,int acquire);
    int (*lookup)(void *,const char *,uint32_t *offset,uint32_t *length);
    void (*read)(void *,uint32_t offset,uint8_t *,uint32_t length);
    int (*reserve)(void *,uint32_t bytes);
    int (*retire)(void *,const char *,int final);
    int (*append)(void *,const char *,const uint8_t *,uint32_t length);
    void (*compact)(void *);
    int (*recover)(void *);
    uint8_t *scratch;
    size_t capacity;
} NvStore;
enum NvResult { NV_OK=0, NV_INVALID=2, NV_MISSING=4, NV_FULL=6, NV_OFFLINE=7,
                NV_ASSERT=-1, NV_BUFFER=-2 };
int nv_name(uint16_t key,char name[40]);
int nv_read(NvStore *,uint16_t key,uint8_t *out,uint32_t size);
int nv_update(NvStore *,const char *,const uint8_t *data,uint32_t size);
int nv_write(NvStore *,uint16_t key,const uint8_t *data,uint32_t size);
#endif

/* The caller at 0x4f060 supplies 240 signed samples. */
#include <stdint.h>

int sample_mean(const int16_t *data, int count)
{
    int sum = 0;
    for (int i = 0; i < count; i++)
        sum += data[i];
    return sum / count;
}

void remove_bias(int16_t *data, int count)
{
    int bias = sample_mean(data, count);
    for (int i = 0; i < count; i++)
        data[i] = (int16_t)(data[i] - bias);
}

typedef struct {
    uint8_t available, reserved;
    uint8_t payload[2880];
} AudioBuffer;

_Static_assert(sizeof(AudioBuffer) == 0xb42, "incompatible audio buffer stride");
static AudioBuffer *const pool = (AudioBuffer *)0x411c3a;

void pool_reset(void)
{
    #pragma GCC unroll 1
    for (int i = 0; i < 8; i++)
        pool[i].available = 1;
}

void *pool_take(void)
{
    for (int i = 0; i < 8; i++) {
        if (pool[i].available) {
            pool[i].available = 0;
            return pool[i].payload;
        }
    }
    return 0;
}

void pool_return(void *payload)
{
    if (!payload) {
        ((void (*)(const char *))0xa03e8)((const char *)0xd24a8);
        return;
    }
    for (int i = 0; i < 8; i++) {
        if (pool[i].payload == payload) {
            pool[i].available = 1;
            return;
        }
    }
}

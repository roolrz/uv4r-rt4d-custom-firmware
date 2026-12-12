#include "at/frame_format.h"
#include <stdint.h>

/* Internal caller supplies an aligned, complete message. Length arithmetic
 * wraps at 16 bits in the module. Do not expose this ABI as a stream parser. */
typedef struct {
    uint8_t marker, command, flags, status;
    uint16_t check, kind, length;
} Message;
_Static_assert(__builtin_offsetof(Message, kind) == 6, "UART length / queue ID");
_Static_assert(sizeof(Message) == QUEUE_HEADER_BYTES, "queue header");
extern void route_message(uint16_t, Message *, uint16_t);

void uart_receive(Message *msg)
{
    uint16_t kind = msg->kind;
    if (msg->marker == AT_FRAME_START) {
        uint16_t size = __builtin_bswap16(kind) + AT_FRAME_OVERHEAD;
        if (((uint8_t *)msg)[size - 1] == AT_FRAME_END) {
            route_message(0, msg, size);
            return;
        }
    }
    route_message(kind, msg, msg->length + QUEUE_OVERHEAD);
}

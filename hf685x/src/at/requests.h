#ifndef FM100_REQUESTS_H
#define FM100_REQUESTS_H
#include <stddef.h>
#include <stdint.h>
enum Decision { UNRESOLVED, INCOMPLETE, POST_MESSAGE, REJECT, ACCEPT, NO_ACTION };
typedef struct {
    uint16_t command, message;
    unsigned size;
    uint8_t bytes[1024+12];
} Request;
enum Decision build_request(Request *,uint8_t cmd,uint8_t *payload,unsigned length,
                            uint8_t *alternate_call);
#endif

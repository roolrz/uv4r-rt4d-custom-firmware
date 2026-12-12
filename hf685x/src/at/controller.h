#ifndef FM100_CONTROLLER_H
#define FM100_CONTROLLER_H
#include "requests.h"

/* Snapshot of channel and contact lookups at the AT task boundary. */
typedef struct {
    uint16_t scan_index;
    uint8_t secondary_selected, contact_index;
    uint16_t bank[16], records[256], access;
    uint32_t channel_id;
    uint32_t self_id, contact_id, default_id;
    uint8_t keys[4], mode, power, monitor, tone, scan, allow_call;
    uint8_t contact_kind, contact_valid, fallback, enabled, call_option;
    uint8_t manual, special, pending, channel_flag;
    uint16_t active_call;
    uint8_t encoded[9], decoded[160];
    uint8_t sms[173]; /* two bytes of metadata, two IDs, flags and 160 bytes */
} Controller;

enum CallResult { CALL_POST, CALL_IGNORED, CALL_FAILED, CALL_SHORT };
int scan_call(Controller *,Request *,unsigned);
enum CallResult call_request(Controller *,Request *,uint8_t status,const uint8_t *,unsigned);
enum Decision settings_request(Controller *,Request *,uint8_t *,unsigned);
enum Decision key_request(Controller *,Request *,const uint8_t *,unsigned,uint8_t *);
#endif

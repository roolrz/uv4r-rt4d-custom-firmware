#ifndef HF685X_SCAN_H
#define HF685X_SCAN_H
#include <stdint.h>

typedef struct {
    uint16_t list, last, hit, follow, tx_index, hold, priority_hold;
    uint16_t ids[16], priority_id, priority_cursor, prior_state, prior_index, remaining;
    uint8_t zone, position, tx_rule, hit_state, cursor, count, phase, priority, priority_count, sleep;
} Scan;

struct Session;
void scan_report_channel(struct Session *,unsigned);
void scan_timeout(struct Session *,unsigned slot);
void scan_control(struct Session *,unsigned operation);
void scan_transition(struct Session *,unsigned event);
void scan_call_request(struct Session *);
void session_reselect(struct Session *,unsigned index);
unsigned session_admission(struct Session *,unsigned policy);
#endif

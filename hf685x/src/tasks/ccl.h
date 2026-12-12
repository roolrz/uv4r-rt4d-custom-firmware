#ifndef HF685X_CCL_H
#define HF685X_CCL_H
#include "router.h"

/* 0x422030..0x4224cb. This is a little-endian snapshot of call control.
 * Bytes with no established role retain their address as a field suffix. */
typedef struct {
    uint8_t cfg30,retries;
    uint16_t ack_timeout;
    uint8_t flag34,phase,parameter,reserved37,format,width,kind,reserved3b,timer7,reserved3d;
    uint16_t cfg3e;
    uint8_t reason,reserved41[3];
    uint32_t source;
    uint8_t option,data[1024],timer13,timer1,timer9,timer11,saved[16],reserved45d[3];
    uint32_t destination;
    uint8_t timer5,call_option,timer_ack,timer3,step,crc_ok,response,cfg46b;
    uint8_t active,slot,sap,extended,tag,blocks,cfg472,reserved473;
    uint16_t wait_period;
    uint8_t preambles,priority;
    uint16_t cursor;
    uint8_t mismatches,headers,work[40],expected_blocks,reserved4a5;
    uint16_t release_period;
    uint8_t received_slot,timer0,timer8,closing,remaining,cfg4ad,abort_pending,op;
    uint8_t cfg4b0,direction;
    uint16_t deadline;
    uint8_t timer14,timer12,timer10,timer6,timer4,timer2,flag4ba,cfg4bb,confirmed,sequence;
    uint16_t size;
    uint8_t pending,mode,cfg4c2,cfg4c3;
    uint16_t offset,initial_period;
    uint8_t attempts,flag4c9,reserved4ca,flag4cb;
} CclState;

typedef struct Ccl {
    CclState state;
    void (*post)(const uint8_t *,unsigned);
    uint8_t part,parts,field_a4,field_a5,field_54;
    unsigned invalid, promiscuous;
} Ccl;
int ccl_control(Router *,unsigned handler,const uint8_t *,unsigned);
void ccl_advance(Router *);
#endif

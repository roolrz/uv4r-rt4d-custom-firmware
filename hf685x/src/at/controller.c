#include "frame_format.h"
#include "controller.h"
#include <string.h>

static void put32(uint8_t *p,uint32_t value)
{
    for (unsigned i=0;i<4;i++) p[i]=value>>(8*i);
}

static void message(Request *r,unsigned id,unsigned type,unsigned n)
{
    uint8_t h[QUEUE_HEADER_BYTES]={0,3,0,4,type,0,id,id>>8,n,0};
    r->message=id;
    r->size=n+QUEUE_OVERHEAD;
    memcpy(r->bytes,h,sizeof h);
    memset(r->bytes+10,0,n);
    r->bytes[n+10]=r->bytes[n+11]=255;
}

static enum CallResult fail(Request *r,uint8_t code)
{
    r->bytes[0]=code;
    return CALL_FAILED;
}

/* 0x2b980. Mode values are the results of the original channel queries.
 * Repeated reads of one selector are assumed stable during this request. */
enum CallResult call_request(Controller *c,Request *r,uint8_t status,
                             const uint8_t *p,unsigned n)
{
    if (!c->enabled) return fail(r,114);
    if (status!=1 && status!=255) return fail(r,109);
    if (!n) return CALL_SHORT;
    unsigned op=p[0];
    if ((op>5 && op!=255) || !c->channel_id || c->channel_id==UINT32_MAX)
        return fail(r,109);
    if (status==255) {
        c->pending=0;
        c->active_call=0;
        message(r,MSG_RELEASE_CALL,1,0);
        return CALL_POST;
    }
    uint32_t dest;
    uint8_t kind;
    if (!op) {
        if (c->scan) {
            message(r,MSG_SCAN_CALL,2,0);
            return CALL_POST;
        }
        if (c->mode==2) {
            c->special=c->channel_flag=0;
            c->pending=1;
            message(r,MSG_ANALOG_CALL,1,0);
            return CALL_POST;
        }
        if (c->mode!=1) return CALL_IGNORED;
        if ((!c->contact_kind || !c->contact_valid) && c->fallback==255)
            return fail(r,109);
        dest=c->contact_id;
        kind=c->contact_kind;
    } else if (op==255) {
        if (!c->access) return fail(r,109);
        c->pending=1;
        c->special=0;
        message(r,0x12bd,1,0);
        return CALL_POST;
    } else {
        if (c->mode==2) return fail(r,114);
        if (op==3) return CALL_IGNORED;
        if (op==4) dest=c->default_id;
        else {
            if (n<5) return CALL_SHORT;
            dest=((uint32_t)p[1]<<24)|(p[2]<<16)|(p[3]<<8)|p[4];
        }
        kind=op==4 ? 3 : op==1 ? 1 : 2;
    }
    message(r,MSG_DIGITAL_CALL,1,14);
    uint8_t *data=r->bytes+10;
    put32(data,dest);
    put32(data+4,c->self_id);
    data[8]=1;
    data[9]=kind;
    data[12]=c->call_option!=0;
    data[13]=op==4 || op==5;
    c->special=op!=0;
    c->active_call=1;
    c->channel_flag=0;
    return CALL_POST;
}

static enum Decision send_setting(Controller *c,Request *r,int on)
{
    message(r,MSG_LINK_REQUEST,1,15);
    uint8_t *data=r->bytes+10;
    put32(data+4,c->self_id);
    data[8]=c->channel_id;
    data[9]=c->channel_id>>8;
    data[10]=on;
    data[11]=c->manual;
    data[13]=1;
    return POST_MESSAGE;
}

enum Decision settings_request(Controller *c,Request *r,uint8_t *p,unsigned n)
{
    if (!n) return INCOMPLETE;
    if (r->command==1) {
        if (!*p || *p>16) *p=1;
        uint16_t id=c->bank[*p-1];
        message(r,MSG_CHANNEL_CHANGE,2,6);
        r->bytes[12]=*p;
        r->bytes[13]=255;
        for (unsigned i=0;i<256;i++) {
            if (c->records[i]==id) {
                r->bytes[14]=i;
                break;
            }
        }
        return POST_MESSAGE;
    }
    if (*p!=0xf0 && *p!=0xf1) return send_setting(c,r,*p==1);
    message(r,0x136d,2,2);
    r->bytes[10]=*p;
    return POST_MESSAGE;
}

enum Decision key_request(Controller *c,Request *r,const uint8_t *p,unsigned n,
                          uint8_t *pending)
{
    if (n<2) return INCOMPLETE;
    if (!p[0] || p[0]>2 || p[1]>1) return REJECT;
    switch (c->keys[(p[0]-1)*2+p[1]]) {
    case 0: *pending=255; return ACCEPT;
    case 4:
        *pending=1;
        message(r,MSG_CHANNEL_POWER,2,2);
        r->bytes[10]=1;
        r->bytes[11]=c->power==0 ? 2 : c->power==2 ? 1 : c->power==1 ? 0 : 255;
        break;
    case 10:
        *pending=2;
        message(r,MSG_MONITOR,2,2);
        r->bytes[10]=c->monitor==1 ? 255 : 1;
        break;
    case 8: case 9:
        *pending=c->keys[(p[0]-1)*2+p[1]]==8 ? 3 : 4;
        return send_setting(c,r,*pending==3);
    case 13:
        *pending=5;
        message(r,MSG_SCAN_REQUEST,2,2);
        r->bytes[10]=!c->scan;
        r->bytes[11]=2;
        break;
    case 22:
        *pending=6;
        message(r,MSG_CHANNEL_PERMISSION,2,2);
        r->bytes[10]=c->allow_call==1 ? 1 : 255;
        r->bytes[11]=255;
        break;
    case 25:
        *pending=7;
        message(r,0x12c8,2,2);
        r->bytes[10]=!c->tone;
        break;
    default: return NO_ACTION;
    }
    return POST_MESSAGE;
}

/* The scan event carries its own channel index. Lookups for this index
 * must be supplied by the caller when it differs from the active channel. */
int scan_call(Controller *c,Request *r,unsigned channel)
{
    if (channel!=c->scan_index) return 0;
    if (c->mode!=1) {
        c->pending=1;
        message(r,MSG_ANALOG_CALL,1,0);
    } else {
        if (c->contact_index==255 || !c->contact_kind || !c->contact_valid) return 0;
        message(r,MSG_DIGITAL_CALL,1,14);
        put32(r->bytes+10,c->contact_id);
        put32(r->bytes+14,c->self_id);
        r->bytes[18]=1;
        r->bytes[19]=c->contact_kind;
        r->bytes[22]=c->call_option!=0;
    }
    c->special=0;
    return 1;
}

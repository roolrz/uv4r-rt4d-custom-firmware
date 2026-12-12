/* FM100B AT controller. Input is a complete message, after stream framing.
 * Addresses passed through call() identify remaining external functions. */
#include "frame_format.h"
#include "events.h"
#include "receive.h"
#include <string.h>

enum Action {
    DELIVER, CONFIRM, CHANNEL_CONFIRM, FORWARD, SIGNAL, ANALOG_START,
    ANALOG_PACKET, CHANNEL_MODE, CALL_VARIANT, CLEAR_STARTED, DELAYED_STATUS,
    ENABLE_COMMANDS, CHECK_WAKE, START_CONFIRM, WAKE, CALL_REMINDER
};
typedef struct { uint16_t kind; enum Action action; uint32_t handler, command; } Event;
static const Event events[] = {
#include "events.inc"
};

uint16_t event_at(unsigned index)
{
    return index<sizeof events/sizeof *events ? events[index].kind : 0;
}

static const Event *lookup(uint16_t kind)
{
    size_t lo=0, hi=sizeof events/sizeof events[0];
    while (lo<hi) {
        size_t mid=lo+(hi-lo)/2;
        if (kind==events[mid].kind) return &events[mid];
        if (kind<events[mid].kind) hi=mid;
        else lo=mid+1;
    }
    return NULL;
}

void at_reply(EventState *s, uint8_t command, uint8_t type, uint8_t status,
                  const uint8_t *payload, unsigned length)
{
    /* The original fixed-size builders initialize the checksum to FFFF.
     * In one's complement arithmetic this adds zero for these headers. */
    if (length>1024) return;
    uint8_t frame[1024+AT_FRAME_OVERHEAD]={AT_FRAME_START,command,type,status,0xff,0xff,length>>8,length};
    if (length) memcpy(frame+AT_HEADER_BYTES,payload,length);
    frame[AT_HEADER_BYTES+length]=AT_FRAME_END;
    uint16_t check=frame_checksum(frame,length+AT_FRAME_OVERHEAD);
    frame[4]=check>>8;
    frame[5]=check;
    s->send(frame,length+AT_FRAME_OVERHEAD);
}

static void payload_reply(EventState *s, uint8_t command, const uint8_t *p, unsigned n)
{
    uint8_t *frame=s->allocate(n+AT_FRAME_OVERHEAD);
    if (!frame) return;
    uint8_t header[AT_HEADER_BYTES]={AT_FRAME_START,command,0,0,0,0,n>>8,n};
    memcpy(frame,header,sizeof header);
    memcpy(frame+AT_HEADER_BYTES,p,n);
    frame[AT_HEADER_BYTES+n]=AT_FRAME_END;
    uint16_t check=frame_checksum(frame,n+AT_FRAME_OVERHEAD);
    frame[4]=check>>8;
    frame[5]=check;
    s->send(frame,n+AT_FRAME_OVERHEAD);
    s->discard(frame);
}

static void sleep_status(EventState *s, int asleep)
{
    at_reply(s,0x3e,asleep ? 0x3e : 0x3f,0,NULL,0);
}

void cancel_idle(EventState *s)
{
    if (!s->timer) return;
    if (s->flags.busy==1) sleep_status(s,0);
    s->call(STOP_TIMER,s->timer,0);
    s->flags.busy=0;
}

void restart_idle(EventState *s)
{
    if (s->alternate && !s->alternate_valid) return;
    const EventChannel *c=s->alternate ? &s->secondary : &s->active;
    if (c->mode==1 && !s->allow_mode1) return;
    if (c->mode==2 && (s->monitor==1 || !c->eligible)) return;
    if (s->blocked || s->inhibit || !s->sleep_enabled) return;
    if (!s->timer) s->timer=s->create_timer(SLEEP_CALLBACK,IDLE_INTERVAL);
    s->call(START_TIMER,s->timer,SLEEP_CALLBACK);
}

static void request_sleep(EventState *s, int notify)
{
    const uint8_t request[12]={0,3,0,4,2,0,0x86,0x12,0,0,0xff,0xff};
    s->flags.busy=1;
    if (notify) {
        sleep_status(s,1);
        s->call(0x9e4dc,1,0);
        s->call(0xa1834,0,0);
    }
    s->post(request,sizeof request);
}

void sleep_expired(EventState *s)
{
    request_sleep(s,1);
}

static void confirm(EventState *s, unsigned command, uint8_t result)
{
    uint8_t key=s->pending_key, value;
    unsigned failed=result!=1;
    if (command==14 && key==6) value=s->query_mode(2)==2;
    else if (command==23 && key==1) value=s->active.power;
    else if (command==21 && key==2) value=s->tone;
    else if (command==65 && key==7) value=s->option;
    else if (command==9 && (key==3 || key==4)) value=!failed;
    else goto ack;
    uint8_t data[2]={key,value};
    at_reply(s,0x3a,0,failed,data,2);
    s->pending_key=0xff;
ack:
    at_reply(s,command,0,failed,NULL,0);
}

static void channel_confirm(EventState *s,unsigned cmd,uint8_t result)
{
    uint8_t position=0xff;
    if (result==1) {
        for (unsigned i=0;i<16;i++) {
            if (s->bank[i]==s->active.id) {
                position=i+1;
                break;
            }
        }
    }
    at_reply(s,cmd,0,result==1 ? 0 : result==2 ? 2 : 1,&position,1);
}

static int skip_idle(uint16_t kind)
{
    switch (kind) {
    case 0x1016: case 0x132d: case 0x12bf: case 0x1010: case 0x1011:
    case 0x134d: case 0x1284: case 0x1288: case MSG_SERIAL_CLOSE: case 0x132e:
        return 1;
    default: return 0;
    }
}

static void handle(EventState *s, const Event *e, uint8_t *p)
{
    uintptr_t packet=(uintptr_t)p;
    switch (e->action) {
    case DELIVER: s->call(e->handler,packet,0); break;
    case SIGNAL: s->call(e->handler,0,0); break;
    case CONFIRM: confirm(s,e->command,p[10]); break;
    case CHANNEL_CONFIRM: channel_confirm(s,e->command,p[10]); break;
    case FORWARD:
        if (e->handler==0x30864) payload_reply(s,e->command,p+10,p[8]+256u*p[9]);
        else {
            uint8_t id[4]={p[13],p[12],p[11],p[10]};
            at_reply(s,10,2,e->command,id,4);
        }
        break;
    case ANALOG_START:
        cancel_idle(s);
        s->call(0x2cc5c,0,0);
        break;
    case ANALOG_PACKET:
        cancel_idle(s);
        s->call(0x2ce60,packet,0);
        break;
    case CHANNEL_MODE:
        if (s->query_mode(1)==2) s->call(0x2c10c,packet,0);
        else if (s->query_mode(1)==1) s->call(0x2c2d4,packet,0);
        break;
    case CALL_VARIANT:
        cancel_idle(s);
        s->call(s->alternate_call ? 0x2d0d0 : 0x2cfec,packet,0);
        break;
    case CLEAR_STARTED:
        s->flags.started=0;
        s->call(0x29734,packet,0);
        break;
    case CALL_REMINDER:
    case DELAYED_STATUS:
        if (e->action==DELAYED_STATUS) {
            cancel_idle(s);
            s->call(0x2e418,packet,0);
        } else s->call(0x2f608,0,0);
        s->call(0x9e4dc,200,0);
        s->call(0xa1834,0,0);
        s->call(0x2f548,0,0);
        break;
    case ENABLE_COMMANDS:
        s->call(0x2f910,0,0);
        s->enabled=1;
        restart_idle(s);
        break;
    case CHECK_WAKE:
        if (s->query_wake() && s->flags.busy==1) request_sleep(s,0);
        break;
    case START_CONFIRM:
        s->flags.started=0;
        confirm(s,1,p[10]);
        break;
    case WAKE:
        s->flags.busy=0;
        cancel_idle(s);
        restart_idle(s);
        sleep_status(s,0);
        break;
    }
}

static void read_sms(EventState *s,uint8_t *record,uint8_t *text,unsigned n,int incoming,unsigned type)
{
    uint8_t out[170];
    unsigned offset=s->alternate_call==1 ? 9 : 5;
    out[0]=type==1 ? 1 : type==2 ? 9 : 2;
    if (out[0]==2) {
        const uint8_t group[4]={0x15,0x72,0x77,0x16};
        memcpy(record,group,4);
    }
    for (unsigned i=0;i<4;i++) {
        out[1+i]=record[3-i];
        if (offset==9) out[5+i]=record[7-i];
    }
    out[offset]=n;
    memcpy(out+offset+1,text,n);
    unsigned length=offset+1+n;
    at_reply(s,incoming ? 7 : 0x11,incoming ? 2 : 0,0,out,length);
}

static void incoming_sms(EventState *s,uint8_t *p)
{
    uint8_t *cache=s->controller->sms;
    unsigned n=p[17];
    memcpy(cache,p+15,2);
    memcpy(cache+2,p+10,4);
    memcpy(cache+6,p+188,4);
    cache[10]=1;
    cache[11]=p[14];
    memset(cache+13,0,160);
    memcpy(cache+13,p+28,n);
    unsigned used=n;
    while (used && !cache[12+used]) used--;
    cache[12]=used+(used&1);
    uint8_t ids[8];
    memcpy(ids,p+10,4);
    memcpy(ids+4,p+188,4);
    /* read_sms receives two IDs. The type is separate in the RAM cache. */
    read_sms(s,ids,p+28,n,1,p[14]);
    memcpy(p+10,ids,4);
}

static void command(EventState *s,uint8_t *packet,unsigned n)
{
    Controller *c=s->controller;
    uint8_t cmd=packet[1], *p=packet+AT_HEADER_BYTES;
    Request r={.command=cmd};
    enum Decision result;
    if (cmd==1) s->flags.started=1;
    if (cmd==0x12 || cmd==0x2b) s->flags.option=cmd==0x2b;
    if ((cmd==0x2e || cmd==0x30) && s->flags.started) {
        at_reply(s,cmd,0,1,NULL,0);
        return;
    }
    switch (cmd) {
    case 1: case 9:
        result=settings_request(c,&r,p,n);
        break;
    case 6:
        switch (call_request(c,&r,packet[3],p,n)) {
        case CALL_POST: s->post(r.bytes,r.size); break;
        case CALL_FAILED:
            at_reply(s,6,2,r.bytes[0],NULL,0);
            restart_idle(s);
            break;
        default: break;
        }
        return;
    case 0x11: {
        uint8_t *cache=c->sms;
        if (!cache[10]) at_reply(s,cmd,0,1,NULL,0);
        else if (cache[12]<=160) read_sms(s,cache+2,cache+13,cache[12],0,cache[11]);
        return;
    }
    case 0x3a:
        result=key_request(c,&r,p,n,&s->pending_key);
        if (result==ACCEPT || result==REJECT) {
            uint8_t code=result==ACCEPT ? 0 : 255;
            const uint8_t data[2]={code,code};
            at_reply(s,cmd,0,result==REJECT,data,2);
            return;
        }
        break;
    case 0x3e:
        if (!s->flags.busy) {
            at_reply(s,cmd,0,0,NULL,0);
            restart_idle(s);
        }
        return;
    default:
        result=build_request(&r,cmd,p,n,&s->alternate_call);
    }
    if (result==POST_MESSAGE) s->post(r.bytes,r.size);
    else if (result==ACCEPT || result==REJECT) at_reply(s,r.command,0,result==REJECT,NULL,0);
}

static void standard(EventState *s,uint8_t *p,unsigned bytes)
{
    --s->queued;
    if (s->draining==1) {
        if (!s->queued) s->draining=0;
        return;
    }
    uint16_t check=p[4]*256u+p[5];
    if (check) {
        p[4]=p[5]=0;
        if (frame_checksum(p,bytes)!=check) {
            at_reply(s,p[1],0,9,NULL,0);
            return;
        }
    }
    if (!s->enabled && p[1]!=0x1a) return;
    cancel_idle(s);
    if (s->controller) command(s,p,bytes-9);
    else if (p[1]==0x3e) {
        if (!s->flags.busy) {
            s->call(0x29510,0x3e,1);
            restart_idle(s);
        }
    } else dispatch_standard(p,&s->flags,s->call);
}

int route_event(EventState *s,uint16_t kind,uint8_t *p,size_t bytes)
{
    if (!p || bytes>65535 || bytes<(kind ? 12u : 9u)) return 0;
    if (!kind && (p[0]!=AT_FRAME_START || p[bytes-1]!=AT_FRAME_END || AT_FRAME_OVERHEAD+256u*p[6]+p[7]!=bytes))
        return 0;
    if (!kind) standard(s,p,bytes);
    else {
        const Event *e=lookup(kind);
        if (e && e->action==FORWARD) {
            unsigned n=e->handler==0x30864 ? p[8]+256u*p[9] : 4;
            if (n>65526 || n+10>bytes) return 0;
        }
        if (s->controller && kind==0x1012) {
            if (bytes<192 || p[17]>160) return 0;
            incoming_sms(s,p);
        } else if (e) {
            int done=s->controller ? notification(s,kind,p,bytes) : 0;
            if (done<0) return 0;
            if (!done) handle(s,e,p);
        }
        if (!skip_idle(kind)) restart_idle(s);
    }
    s->call(RELEASE_PACKET,(uintptr_t)p,0);
    return 1;
}

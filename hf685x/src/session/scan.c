#include "frame_format.h"
#include "service_pc.h"
#include "session.h"
#include <string.h>

enum { SCAN_BASE=7984, LIST_SIZE=64, MEMBERS=16, LIST_COUNT=32 };
static unsigned half(const uint8_t *p) { return p[0]+256u*p[1]; }
static unsigned channel(Session *s,unsigned index,unsigned field)
{
    return channel_query(s->book,index,field);
}
static unsigned find(Session *s,unsigned id)
{
    for (unsigned i=0;i<CHANNEL_COUNT;i++)
        if (channel(s,i,CHANNEL_ID)==id) return i;
    return UINT16_MAX;
}
static unsigned resolve(Session *s,unsigned id)
{
    return id>256 ? UINT16_MAX : find(s,id);
}
static unsigned transmit_index(Session *s)
{
    Scan *a=&s->scan;
    switch (a->tx_rule) {
    case 0: return s->scanning;
    case 1: return a->last;
    case 2: return a->hit;
    case 3:
        if (a->list<LIST_COUNT) {
            const uint8_t *b=s->book->config;
            unsigned slot=b[SCAN_BASE+LIST_SIZE*a->list+58];
            return resolve(s,half(b+10054+2*slot));
        }
        break;
    }
    return UINT16_MAX;
}

#define ACTION(fn,x) s->router->service(fn,x,0,0,0)
#define TIMER(id,delay) sp_timer_start(s->router,id,delay)
static void cancel(Session *s,unsigned first)
{
    for(unsigned i=first;i<=9;i++) sp_timer_stop(s->router,i);
}

static void put16(uint8_t *p,unsigned value)
{
    p[0]=value;
    p[1]=value>>8;
}

/* 0x71268 posts a copy. The receiver must copy the synchronous view. */
static void indicate(Session *s,unsigned state)
{
    if (!s->post) { ACTION(0x71268,state); return; }
    Scan *a=&s->scan;
    uint8_t message[22]={0,4,0,3,2,0,0x20,0x11,10,0,state};
    if (s->book->config[7986]==1) ACTION(PC_IND_OUTPUT0_250,state==1);
    if (state!=2) session_prompt(s->router,state==1 ? 23 : 24);
    if (state) {
        message[12]=state==2 ? s->zone : a->zone;
        message[14]=state==2 ? s->position : a->position;
        put16(message+16,state==2 ? s->active : s->scanning);
    }
    if (a->priority==1 && a->priority_count &&
        a->priority_id==channel(s,s->active,CHANNEL_ID)) message[18]=1;
    message[20]=message[21]=255;
    s->post(message,sizeof message);
}

/* 0x71e94, consumed by the AT task's 0x110c handler. */
void scan_report_channel(Session *s,unsigned index)
{
    if (!s->post) { ACTION(0x71e94,index); return; }
    uint8_t message[18]={0,4,0,3,2,0,12,17,6,0,s->scan.zone};
    put16(message+12,channel(s,index,CHANNEL_ID));
    put16(message+14,index);
    message[16]=message[17]=255;
    s->post(message,sizeof message);
}

static unsigned next_id(Session *s)
{
    Scan *a=&s->scan;
    if (a->priority==1) {
        if (a->phase==1) {
            if (!a->cursor || a->cursor>MEMBERS) return UINT16_MAX;
            unsigned i=a->cursor-1;
            if (i>a->count) a->cursor=0;
            return a->ids[i];
        }
        if (a->phase==2) {
            unsigned id=channel(s,a->prior_index,CHANNEL_ID);
            a->phase=0;
            if (s->book->config[7986]==1) ACTION(PC_IND_OUTPUT0_250,0);
            session_prompt(s->router,23);
            return id;
        }
        if (a->priority_id!=channel(s,s->active,CHANNEL_ID)) {
            a->priority_cursor=1;
            return a->priority_id;
        }
    }
    if (a->cursor>=a->count || a->cursor>=MEMBERS) a->cursor=0;
    return a->ids[a->cursor++];
}

/* 0x71448. */
void scan_transition(Session *s,unsigned event)
{
    Router *r=s->router;
    Scan *a=&s->scan;
    if (s->state) return;
    switch (event) {
    case 0:
        indicate(s,0);
        a->hit_state=r->scan=0;
        cancel(s,7);
        break;
    case 1:
        if (r->scan!=1) indicate(s,1);
        r->scan=1;
        a->hit_state=0;
        s->zone_copy=a->zone;
        session_reselect(s,resolve(s,next_id(s)));
        break;
    case 2:
        if (!r->scan) return;
        if (r->scan!=4) indicate(s,2);
        cancel(s,7);
        a->last=s->active;
        a->prior_state=1;
        a->hit_state=r->scan=2;
        break;
    case 3:
        if (!r->scan) return;
        cancel(s,8);
        a->last=a->hit=s->active;
        r->scan=3;
        break;
    case 4:
        if (!r->scan || r->inhibit) return;
        r->scan=4;
        TIMER(8,a->hold);
        if (a->priority==1 && a->priority_hold) TIMER(9,a->priority_hold);
        break;
    }
}

/* The priority ID is kept outside the regular list. Without a priority,
 * analog entries precede all other entries in their original order. */
static unsigned members(Session *s,const uint8_t *list)
{
    Scan *a=&s->scan;
    unsigned current=channel(s,s->active,CHANNEL_ID);
    unsigned priority=half(list+54);
    if (!priority) priority=current;
    a->priority=a->priority_count=priority<=256;
    a->priority_id=a->priority ? priority : 0;
    a->priority_cursor=a->prior_state=a->prior_index=a->remaining=0;
    uint16_t other[MEMBERS];
    unsigned n=0,m=0;
    for(unsigned i=0;i<=list[5];i++) {
        unsigned id=i ? half(list+22+2*(i-1)) : current;
        if (i && (!id || id==current)) continue;
        if (a->priority) {
            if (id!=priority) a->ids[n++]=id;
        } else if (channel(s,i ? find(s,id) : s->active,CHANNEL_MODE)==2)
            a->ids[n++]=id;
        else other[m++]=id;
    }
    if (m) memcpy(a->ids+n,other,m*sizeof *other);
    a->count=n+m;
    return a->count+a->priority_count;
}

static void start(Session *s)
{
    Scan *a=&s->scan;
    unsigned number=channel(s,s->active,35);
    if (!number || number>LIST_COUNT) { session_signal(s,0x110b); return; }
    const uint8_t *b=s->book->config;
    const uint8_t *list=b+SCAN_BASE+(number-1)*LIST_SIZE;
    if (list[5]>=MEMBERS) { session_signal(s,0x110b); return; }
    a->list=number-1;
    s->scanning=a->last=a->hit=s->active;
    a->follow=list[56];
    a->tx_rule=list[57];
    a->tx_index=transmit_index(s);
    a->hold=s->release_mode==1 ? 500*b[7984] : s->release_mode==2 ? 500*b[7985] : 0;
    a->priority_hold=2000;
    if (members(s,list)<=1) { session_signal(s,0x110b); return; }
    sp_timer_stop(s->router,5);
    ACTION(PC_TIMER_DETACH_HANDLE,s->timer);
    a->sleep=0;
    a->zone=s->zone;
    if (s->router->status!=3) s->router->scan=5;
    else {
        a->phase=0;
        scan_transition(s,1);
    }
}

void scan_control(Session *s,unsigned operation)
{
    Scan *a=&s->scan;
    if (operation==1) start(s);
    else if (!operation && s->router->scan) {
        if (s->book->config[94]) a->sleep=1;
        s->zone_copy=a->zone;
        a->cursor=a->count=0;
        session_reset_link(s->router);
        scan_transition(s,0);
        if (!s->state) {
            s->alternate=0;
            s->setting=2;
            session_reselect(s,s->scanning);
        }
    } else if (operation==2) {
        indicate(s,2);
        s->zone_copy=a->zone;
        scan_transition(s,4);
        s->setting=2;
        session_reselect(s,s->scanning);
    }
}

/* 0x71f64. A busy task remembers just the request ID. */
void scan_call_request(Session *s)
{
    Scan *a=&s->scan;
    Router *r=s->router;
    if (s->alert==1) session_clear_alert(s);
    if (!r->scan) return;
    if (r->module==4 && s->current_kind==3) { session_call_result(s,1,1); return; }
    if (r->guard==1 || r->status!=3) { s->deferred_id=MSG_SCAN_CALL; return; }
    if (a->follow==1 && a->hit_state==2) {
        if (channel(s,s->active,16)) {
            s->policy=channel(s,s->active,15);
            if (session_admission(s,s->policy)==2) {
                session_prompt(s->router,9);
                session_result(s,0,8,r->reset);
                return;
            }
        }
        scan_report_channel(s,s->active);
    } else {
        unsigned index=transmit_index(s);
        if (index==s->active) scan_report_channel(s,index);
        else session_reselect(s,index);
    }
    cancel(s,7);
    sp_timer_stop(s->router,5);
    a->phase=0;
    r->scan=3;
}

/* 0x71830 resumes the list. 0x71100 saves the previous position and
 * configured dwell period before visiting the priority channel. */
void scan_timeout(Session *s,unsigned slot)
{
    Scan *a=&s->scan;
    if (slot==5) {
        a->hit_state=0;
        sp_timer_stop(s->router,5);
        sp_timer_stop(s->router,9);
        ACTION(PC_TIMER_DETACH_HANDLE,s->timer);
        indicate(s,1);
        a->phase=0;
        scan_transition(s,1);
    } else if (slot==6) {
        if (a->priority_count && a->priority_id==channel(s,s->active,CHANNEL_ID)) return;
        a->priority_cursor=1;
        a->remaining=s->router->service(PC_TIMER_SLOT_PERIOD,5,s->thread,0,0);
        a->prior_state=s->router->scan;
        a->prior_index=s->active;
        sp_timer_stop(s->router,8);
        a->phase=1;
        session_reselect(s,resolve(s,a->priority_id));
    }
}

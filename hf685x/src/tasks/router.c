#include "frame_format.h"
#include "service_pc.h"
#include "router.h"
#include "app_events.h"
#include "msgproc.h"
#include "ccl.h"
#include "session.h"

enum Argument { PACKET_ARG, EVENT_ARG, ZERO_ARG };
typedef struct { uint16_t tree, id; uint32_t target; enum Argument arg; } Route;
static const Route routes[]={
#include "services.inc"
};

static const Route *lookup(unsigned tree,unsigned id)
{
    unsigned lo=0,hi=sizeof routes/sizeof routes[0];
    while (lo<hi) {
        unsigned m=(lo+hi)/2;
        const Route *r=routes+m;
        if (r->tree==tree && r->id==id) return r;
        if (r->tree<tree || (r->tree==tree && r->id<id)) lo=m+1;
        else hi=m;
    }
    return 0;
}

#define CALL(fn) s->service(fn,0,0,0,0)
#define ONE(fn,a) s->service(fn,a,0,0,0)
#define TWO(fn,a,b) s->service(fn,a,b,0,0)
#define FOUR(fn,a,b,c,d) s->service(fn,a,b,c,d)

static void ccl(Router *s,unsigned state,unsigned id,unsigned packet,unsigned length)
{
    /* State 1..5 select five distinct call-control handlers. */
    unsigned timer=0, target=0;
    if (id==209 && state<=4) target=0x37eac;
    else if (state==1 && id==215) {
        if (s->ccl_timer[1]==1) {
            s->ccl_timer[1]=0;
            if(!ccl_control(s,0x3768c,0,0)) FOUR(0x3768c,s->saved[0],s->saved[1],s->saved[2],s->saved[3]);
        }
        return;
    } else if (state==2 && id==200) { timer=2; target=0x3939c; }
    else if (state==3 && id==201) { timer=3; target=0x39a58; }
    else if (state==4 && id==214) { timer=4; target=0x39fe0; }
    else if (state==5 && (id==202 || id==0x4e9)) { timer=5; target=0x3a0e8; }
    else if (state==4 && id==0x4e7) {
        if(!ccl_control(s,0x3879c,s->message,s->available)) ONE(0x3879c,packet);
        FOUR(PC_TIMER_SCHEDULE,14,s->ccl_period,s->ccl_thread,0);
        s->ccl_timer[4]=1;
        if(s->ccl) s->ccl->state.timer14=1;
        return;
    }
    if (target) {
        if (s->ccl_timer[timer]==1) {
            s->ccl_timer[timer]=2;
            if(!ccl_control(s,target,s->message,s->available)) CALL(target);
        }
        return;
    }
    static const unsigned transitions[5][11]={
        [0]={[0]=0x38924,[1]=0x38a78,[2]=0x38cc0,[3]=0x38924,[5]=0x39074,[8]=0x390f8},
        [1]={[1]=0x39724,[2]=0x39728},
        [2]={[1]=0x39a70,[2]=0x38f2c,[5]=0x39074,[8]=0x390f8},
        [4]={[0]=0x3a1e0,[3]=0x3a32c,[5]=0x3a61c,[8]=0x3a898,[10]=0x3a800}
    };
    if (id>=0x110 && id<=0x11a) {
        target=transitions[state-1][id-0x110];
        if (target) {
            if(s->ccl && s->ccl->post && s->message) {
                if(length>s->available || length+(length&1)>s->available) {
                    s->ccl->invalid++;
                    return;
                }
                for(unsigned i=0;i<length;i+=2) {
                    uint8_t b=s->message[i];
                    s->message[i]=s->message[i+1]; s->message[i+1]=b;
                }
                ccl_control(s,target,s->message,length);
                return;
            }
            ONE(0x358b4,packet);
            ONE(target,packet);
        }
    }
}

/* 0x58368 and 0x58698 translate SP selectors into task timer slots.
 * Without a session, preserve the dispatch-only trace boundary. */
static const uint8_t sp_slots[]={0,10,13,1,9,2,3,4,5,6,16,7,8,12,15,14,17,18,19,20,21,22};

void sp_timer_start(Router *r,unsigned selector,uint32_t delay)
{
    if(!r->session) { r->service(PC_SP_TIMER_START,selector,delay,0,0); return; }
    if(selector>=sizeof sp_slots) return;
    unsigned slot=sp_slots[selector];
    r->service(PC_TIMER_SCHEDULE,slot,delay,r->session->thread,0);
    r->timer[slot]=1;
}

void sp_timer_stop(Router *r,unsigned selector)
{
    if(!r->session) { r->service(PC_SP_TIMER_STOP,selector,0,0,0); return; }
    if(selector>=sizeof sp_slots || selector==17 || selector==18) return;
    unsigned slot=sp_slots[selector];
    r->service(PC_TIMER_CANCEL,slot,r->session->thread,0,0);
    r->timer[slot]=3;
}

static void sleep_check(Router *s,int retry)
{
    if (s->scan || (!retry && (s->inhibit || s->activity))) return;
    s->sleep_flags|=8;
    if (!s->waiting && s->mode==2 &&
        (retry ? s->status==3 && !s->activity : s->busy_ticks>6)) {
        sp_timer_stop(s,12);
        if (retry) sp_timer_stop(s,20);
        if(s->session && s->session->post && s->session->book) session_idle(s->session);
        else CALL(0x5d9a0);
    } else if (retry && (s->session && s->session->book && s->session->book->config &&
                         s->session->book->size>94 ? s->session->book->config[94] : CALL(0x57d74))) {
        sp_timer_start(s,20,5000);
        s->sleep_flags=1;
    }
}

static void timeout(Router *s,unsigned slot)
{
    static const unsigned handlers[9]={
        0x6c174,0x6899c,0,0x6e714,0x5dd64,0x71830,0x71100,0x54a80,0x5d9a0
    };
    if (slot==9) { s->timer[slot]=2; return; }
    if (s->timer[slot]!=1) return;
    if (slot==20) {
        session_prompt(s,17);
        sp_timer_start(s,19,60000);
        return;
    }
    if (slot==21) { sleep_check(s,1); return; }
    if (slot!=12 && slot!=15) s->timer[slot]=2;
    if (slot==2) {
        session_end(s,1,255);
        if(s->session) session_empty_notice(s->session,116,0x1014);
        else ONE(0x5b6d0,116);
    } else if (slot<9) {
        Session *session=s->session;
        if ((slot==0 || slot==1 || slot==3 || slot==4) && session && session->post && session->book &&
            session->book->config && session->book->size>=CONFIG_SIZE)
            session_timeout(session,slot);
        else if ((slot==5 || slot==6) && session && session->router==s && session->book &&
            session->book->config && session->book->size>=CONFIG_SIZE)
            scan_timeout(session,slot);
        else if(slot==7 && session && session->book && session->post) session_link_retry(session);
        else if(slot==8 && session && session->post && session->book) session_idle(session);
        else if (slot!=3 || s->timer_mode==1) CALL(handlers[slot]);
    } else if (slot==10) {
        session_prompt(s,10);
        sp_timer_start(s,2,3000);
        if(s->session && s->session->post) session_duration(s->session);
        else CALL(0x6ec0c);
    } else if (slot==12) {
        if(s->session && s->session->post && s->session->book && s->session->book->config && s->session->book->size>=CONFIG_SIZE) {
            s->mode=2; s->busy_ticks=0;
            session_sample(s->session);
            FOUR(PC_TIMER_ARM_HANDLE,s->session->receiver_timer,0x5d2d8,10,0);
            if(!s->session->prompt_blocked && s->module!=4) sp_timer_start(s,12,s->delay);
        } else CALL(0x5d52c);
        s->timer[slot]=2;
    } else if (slot==15) {
        if (s->session && s->session->post && s->session->book &&
            s->session->book->config && s->session->book->size>=CONFIG_SIZE)
            session_timeout(s->session,slot);
        else if (s->timer_mode==1) CALL(0x6e714);
        else if (s->session && s->session->router==s && s->session->book &&
                 s->session->book->config && s->session->book->size>=CONFIG_SIZE)
            session_dispatch(s->session,s->selector,0);
        else TWO(0x6bca8,s->selector,0);
        s->timer[slot]=2;
    }
}

static void request(Router *s,unsigned id,unsigned address,unsigned fallback)
{
    uint8_t *p=s->message;
    if (s->session && s->session->router==s && p && s->available>=8 &&
        p[6]+256u*p[7]==id && session_message(s->session,p,s->available,address)) return;
    if (id==MSG_ANALOG_CALL) CALL(fallback);
    else ONE(fallback,id==MSG_SCAN_CALL ? id : address);
}

static void traffic(Router *s,unsigned id,unsigned p)
{
    switch (id) {
    case MSG_ANALOG_CALL: ONE(0x65ed8,1); request(s,id,p,0x6d600); break;
    case MSG_DIGITAL_CALL: ONE(0x65ed8,1); request(s,id,p,0x6ca28); break;
    case MSG_RELEASE_CALL: ONE(0x65ed8,0); request(s,id,p,0x6a160); break;
    case 0x1003:
        session_reset_link(s); session_mode_restore(s); sp_timer_stop(s,5);
        session_end_notice(s,1,1); s->module=0;
        break;
    case 0x1126:
        if (s->timer[2]==1) {
            sp_timer_stop(s,5); session_end(s,1,255); session_mode_restore(s);
        }
        break;
    case 0x12bd:
        ONE(0x65ed8,1);
        if(s->session && s->session->post && s->session->book &&
           s->session->book->config && s->session->book->size>=CONFIG_SIZE)
            session_primary(s->session);
        else CALL(0x7bfd4);
        break;
    }
}

static void change_channel(Router *s,unsigned id,unsigned p)
{
    switch (id) {
    case MSG_CHANNEL_CHANGE: s->channel_update=0; request(s,id,p,0x5c0e4); break;
    case 0x128f:
        s->channel_update=1;
        if(!session_tune(s->session,id,s->message,s->available)) ONE(0x627d0,p);
        break;
    case 0x1291:
        s->channel_update=2;
        if(!session_tune(s->session,id,s->message,s->available)) ONE(0x62b80,p);
        break;
    case 0x12c4:
        s->channel_update=3;
        if(!session_tune(s->session,id,s->message,s->available)) ONE(0x63938,p);
        break;
    case 0x12c6:
        s->channel_update=4;
        if(!session_tune(s->session,id,s->message,s->available)) ONE(0x63e38,p);
        break;
    }
}

static void completion(Router *s,unsigned p)
{
    if (s->status<=2) {
        s->guard=0;
        if (s->pending==1) {
            s->pending=s->module=0;
            if(s->session) session_stop_receiver(s->session);
            else ONE(0x5b10c,1);
        }
        if (!s->status) ONE(0x65794,p);
        else CALL(0x5a4dc);
    } else if (!s->pending) CALL(0x5d7e8);
    else {
        s->pending=0;
        if (s->reset!=10 && !s->guard) {
            ONE(0x5a124,p); session_reset_link(s); sp_timer_start(s,12,s->delay);
        }
    }
}

static void control(Router *s,unsigned id,unsigned p)
{
    if(s->session && s->session->router==s &&
       (session_internal(s->session,id,s->message,s->available) ||
        session_serial(s->session,id,s->message,s->available) ||
        session_action(s->session,id,s->message,s->available) ||
        session_control(s->session,id,s->message,s->available))) return;
    switch (id) {
    case 0x4e3: completion(s,p); break;
    case 0x5fb: case 0x623: case 0x65f: case 0x6b0:
        if (id==0x6b0) sp_timer_stop(s,15);
        s->ready_a|=id==0x5fb ? 4 : id==0x623 ? 2 : id==0x65f ? 1 : 16;
        if (id==0x5fb) ONE(0x581ac,p);
        CALL(0x5bf30);
        break;
    case 0x5fd: case 0x625: case 0x661:
        s->ready_b|=id==0x5fd ? 4 : id==0x625 ? 2 : 1;
        CALL(0x65290);
        break;
    case 0x5fe: sp_timer_stop(s,6); ONE(0x5a5b8,p); CALL(0x6def8); break;
    case 0xe11: ONE(s->activity && s->secondary_status!=4 ? 0x78954 : 0x5b290,p); break;
    case MSG_CHANNEL_CHANGE: case 0x128f: case 0x1291: case 0x12c4: case 0x12c6:
        change_channel(s,id,p); break;
    case 0x1136:
        if(s->session) session_stop_receiver(s->session);
        else ONE(0x5b10c,1);
        ONE(0x79098,p);
        break;
    case 0x1137: CALL(0x792d8); ONE(0x5d5b0,1); break;
    case 0x113c: {
        ONE(PC_FRAME_LOG,0xd3027);
        NvStore *store=s->session?s->session->store:NULL;
        if(store && store->recover) {
            if(store->lock) store->lock(store->context,1);
            s->session->storage_result=store->recover(store->context);
            if(store->lock) store->lock(store->context,0);
        } else CALL(0x842a8);
        break;
    }
    case 0x11cc: if (!s->sleep_flags) ONE(0x78800,p); break;
    case 0x11fc: case 0x1203: case 0x120c: case 0x120e:
        s->auxiliary=id==0x1203;
        TWO(0x78df8,p,id==0x11fc ? 0 : id==0x1203 ? p : 0x22d9);
        break;
    case 0x11fd: case 0x120d: case 0x120f:
        s->auxiliary=0; CALL(0x79034); break;
    case 0x126c:
        if(!s->session || !session_query(s->session,id)) TWO(0x5fe78,0x126d,s->module);
        break;
    case 0x1286: sleep_check(s,0); break;
    case 0x129a: case 0x129c:
        if (s->call_phase==3) {
            ONE(PC_AUDIO_STREAM_MAP,4); CALL(PC_AUDIO_CLEAR_GATE2); s->call_phase=0;
        }
        CALL(id==0x129a ? 0x5fb50 : 0x5fbb0);
        break;
    case 0x12a1: ONE(PC_AUDIO_STREAM_MAP,4); CALL(PC_AUDIO_CLEAR_GATE2); ONE(0x680fc,1); break;
    }
}

void service_tree(Router *s,unsigned tree,unsigned id,unsigned p,unsigned length)
{
    if (!tree || tree>7) return;
    const Route *r=lookup(tree,id);
    if (r) {
        if(tree==7 && s->session && s->session->router==s &&
           (session_query(s->session,id) || session_channel_edit(s->session,id,s->message,s->available) ||
            session_tune(s->session,id,s->message,s->available) ||
            session_directory(s->session,id,s->message,s->available) ||
            session_internal(s->session,id,s->message,s->available) ||
            session_radio_settings(s->session,id,s->message,s->available) ||
            session_tables(s->session,id,s->message,s->available) ||
            session_action(s->session,id,s->message,s->available) ||
            session_serial(s->session,id,s->message,s->available) ||
            session_records(s->session,id,s->message,s->available) ||
            session_options(s->session,id,s->message,s->available))) return;
        if(tree<=5 && ccl_control(s,r->target,s->message,s->available)) return;
        if(tree==6 && s->session && s->session->router==s &&
           session_event(s->session,id,s->message,s->available)) return;
        unsigned first=r->arg==PACKET_ARG ? p : r->arg==EVENT_ARG ? id : 0;
        if (tree==7 && (id==MSG_CHANNEL_POWER || id==0x1118 || id==0x113b || id==MSG_CHANNEL_PERMISSION || id==MSG_SCAN_REQUEST || id==MSG_SCAN_CALL)) {
            request(s,id,p,r->target);
        }
        else if(tree==7 && id==0x122d && s->session) prompt_stop(s->session,0);
        else if (r->target==0x6d3b8) {
            if(s->session && s->session->router==s && s->message && length<=s->available &&
               session_message(s->session,s->message,length,p)) return;
            unsigned op=id==0x1005 ? 3 : id==0x1006 ? 7 : id==0x1007 ? 14 : 13;
            FOUR(r->target,p,op,length,0);
        } else if (r->target==0x7af64 || r->target==0x7b68c)
            TWO(r->target,p,id);
        else ONE(r->target,first);
    } else if (tree<=5) ccl(s,tree,id,p,length);
    else if (id>=200 && id<=222) {
        unsigned offset=id-200;
        unsigned mask=tree==6 ? 0x848f : 0x701370;
        if (mask&(1u<<offset)) timeout(s,offset);
    } else if (tree==6) traffic(s,id,p);
    else control(s,id,p);
}

static void application(Router *s,unsigned id,unsigned p)
{
    static const struct { unsigned id,target; } commands[]={
        {0xe24,0x85810},{0xe27,0x865a8},{0x1010,0x87640},{0x1011,0x876f8},
        {0x1013,0x878b0},{0x1014,0x87890},{0x1016,0x877d8},{0x1018,0x878b0},
        {0x101d,0x85920},{0x1100,0x84eb0},{0x1101,0x84fb8},{0x110c,0x867d8},
        {0x110d,0x85028},{0x1120,0x869a4}
    };
    if (id==0x10ff) {
        ONE(0x84e4c,p);
        CALL(0x862b0);
    } else if (id==0x1103 || id==0x1108 || id==0x1109) TWO(0x85948,id,p);
    else for (unsigned i=0;i<sizeof commands/sizeof *commands;i++)
        if (commands[i].id==id) { ONE(commands[i].target,p); break; }
}

static void sp(Router *s,unsigned outer,unsigned packet,unsigned type,unsigned id,unsigned n)
{
    if (outer>=200 && outer<230) ONE(TIMER_DELIVERED,outer);
    if (outer>=200 && outer<=222) {
        unsigned bit=1u<<(outer-200);
        if (bit&0x7b7371) { service_tree(s,7,outer,packet,n); return; }
        if (bit&0x48c8e) { service_tree(s,6,outer,packet,n); return; }
    }
    if (!packet) return;
    if (type==1 || type==2) service_tree(s,type+5,id,packet,n);
    else if (session_auxiliary(s->session,type,id,s->message,s->available)) return;
    else if (type==3) {
        static const unsigned handlers[]={0x79b9c,0x79acc,0x79d6c,0x79cb8,0x79f14,
            0x79e74,0x79748,0x79574,0x798cc,0x79998};
        if (id==0x1176 || id==0x1178) ONE(id==0x1176 ? 0x7722c : 0x772a0,packet);
        if (id>=0x202a && id<=0x203c && !(id&1)) ONE(handlers[(id-0x202a)/2],packet);
    } else if (type==10) {
        if (id==0x2af8) ONE(0x3edc8,packet);
        if (id==0x2afa) ONE(0x3f0e0,packet);
        if (id==0x2afd) ONE(0x3ef44,packet);
    }
}

static void call_control(Router *s,unsigned outer,unsigned p,unsigned type,unsigned id,unsigned n)
{
    if (outer>=200 && outer<=215) {
        ONE(TIMER_DELIVERED,outer);
        if (s->phase<=5) service_tree(s,s->phase,outer,p,n);
    } else if (type==1 && s->phase<=5) service_tree(s,s->phase,id,p,n);
    else if (type==2) {
        switch (id) {
        case 0x4d5: if(!ccl_control(s,0x3b64c,s->message,s->available)) ONE(0x3b64c,p); break;
        case 0x4d8: if(!ccl_control(s,0x3b32c,s->message,s->available)) ONE(0x3b32c,p); break;
        case 0x5fa: if(!ccl_control(s,0x3b40c,s->message,s->available)) ONE(0x3b40c,p); break;
        case 0x5fc: if(!ccl_control(s,0x3b554,s->message,s->available)) ONE(0x3b554,p); break;
        case 0x5ff: if(!ccl_control(s,0x3b30c,s->message,s->available)) ONE(0x3b30c,p); break;
        }
    }
}

void key_event(Router *s,unsigned key,unsigned action)
{
    unsigned value=0;
    if (!key) {
        if (action==0xfa00 || action==0xfb00) {
            s->key_down=action==0xfa00;
            if (s->key_down) s->special=0;
            value=action;
        }
    } else if (key==10) value=0xfa0a;
    else if (key<=9 && (action==0xfa00 || action==(key==1 ? 0xfb00 : 0xfc00)))
        value=action+key;
    s->key_event=value;
}

void route_worker(Router *s,enum Worker worker,uint16_t outer,uint32_t p,
                  uint16_t type,uint16_t id,uint16_t n)
{
    switch (worker) {
    case SP:
        sp(s,outer,p,type,id,n);
        if (outer==0x522) return;
        break;
    case CCL:
        if (!p) return;
        call_control(s,outer,p,type,id,n);
        if (outer==0x119 || outer==0x132) return;
        break;
    case APP:
        if(!application_event(s->app,id,s->message,s->available)) application(s,id,p);
        break;
    case KEY:
        if (outer==0xe17 && p) {
            key_event(s,type,id);
            FOUR(PC_QUEUE_POST,0xe24,s->key_event,14,s->key_thread);
        }
        break;
    case MSGPROC:
        if(process_frame(s->frames,s->message,s->available)) break;
        if (type==QUEUE_ENDPOINT_DIGITAL) ONE(0x46480,p);
        if (type==QUEUE_ENDPOINT_ANALOG) ONE(0x4e43c,p);
        break;
    }
    if (p) ONE(DISCARD_MESSAGE,p);
}

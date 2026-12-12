#include "frame_format.h"
#include "service_pc.h"
#include "session.h"
#include <string.h>

#define ONE(fn,a) r->service(fn,a,0,0,0)
#define TWO(fn,a,b) r->service(fn,a,b,0,0)
#define RUN(fn) ONE(fn,0)

static unsigned channel(Session *s,unsigned field)
{
    return channel_query(s->book,s->active,field);
}

/* 0x5992c. There are two consumers of 0x1016. The extended copy has
 * seven extra bytes but retains the original inner length. */
void session_result(Session *s,unsigned result,unsigned reason,unsigned op)
{
    Router *r=s->router;
    if(!s->post) { r->service(0x5992c,result,reason,op,0); return; }
    uint8_t m[23]={0,4,0,3,1,0,0x16,16,4,0,result,reason,op,s->call_option,255,255};
    unsigned mode=channel(s,1);
    if(mode==2) s->post(m,16);
    else if(mode==1 && reason!=11) {
        m[16]=s->current_kind;
        for(unsigned i=0;i<4;i++) m[17+i]=s->target>>(8*i);
        m[21]=m[22]=255;
        s->post(m,sizeof m);
    }
    s->post(m,16);
}

void session_end_notice(Router *r,unsigned result,unsigned reason)
{
    Session *s=r->session;
    if(!s || !s->post) { TWO(0x59bd4,result,reason); return; }
    uint8_t m[24]={0,4,0,3,1,0,0x14,16,12};
    memset(m+10,255,14);
    m[16]=result; m[17]=s->release_mode; m[19]=reason;
    s->post(m,sizeof m);
}

/* 0x6a450 */
void session_end(Router *r,unsigned result,unsigned reason)
{
    Session *s=r->session;
    if(!s || !s->post || !s->book || !s->book->config || s->book->size<CONFIG_SIZE) {
        TWO(0x6a450,result,reason); return;
    }
    session_reset_link(s->router); RUN(PC_IND_BOTH_500); RUN(PC_IND_OUTPUT1);
    if(r->waiting==1) ONE(PC_IND_OUTPUT1_ALIAS1,1);
    if(s->monitor_flag==1) {
        s->monitor_flag=0;
        if(s->monitor!=1) { ONE(PC_TIMER_DETACH_HANDLE,s->monitor_timer); RUN(PC_AUDIO_OUTPUT_OFF); }
    }
    if(!s->monitor || (s->monitor_state!=2 && s->monitor_state!=3)) RUN(PC_AUDIO_CLEAR_GATE2);
    session_end_notice(r,result,reason);
    r->module=0;
    if(!s->retry) session_mode_restore(s->router);
    if(s->level<=20) { ONE(PC_IND_OUTPUT0_500,1); sp_timer_start(r,19,60000); }
    if(!r->guard && r->status==3) sp_timer_start(r,12,r->delay);
    if(r->status) scan_transition(s,4);
    r->sleep_flags&=1;
}

static void notice(Session *s,unsigned id,unsigned a,unsigned b)
{
    uint8_t msg[14]={0,4,0,3,1,0,id,id>>8,2,0,a,b,255,255};
    s->post(msg,sizeof msg);
}

static void progress(Session *s,unsigned value)
{
    uint8_t msg[16]={0,4,0,3,1,0,0x21,16,4,0,s->progress,value,
                     s->router->reset,s->release_mode,255,255};
    s->post(msg,sizeof msg);
}

static unsigned hang_time(Session *s)
{
    if(s->current_kind==1) return 500u*s->book->config[92];
    if(s->current_kind==2) return 500u*s->book->config[91];
    return 0;
}

/* 0x6a5bc. Keep the response window open only when the channel permits it. */
static void reply_window(Session *s,int receiving)
{
    Router *r=s->router;
    unsigned delay=s->priority==1 ? 0 : hang_time(s),reason=255;
    if(r->timer[1]==2 && !receiving) {
        reason=17; delay=s->option==1 ? 1500 : 0;
        session_prompt(r,11);
    }
    if((s->option==1 && !r->inhibit) || !delay || s->alert) {
        session_end(r,1,reason);
    } else {
        ONE(PC_IND_BOTH_500,1); notice(s,0x1018,1,reason);
        sp_timer_start(r,5,delay); r->module=2;
    }
}

static void remember_reply(Session *s,int receiving)
{
    Router *r=s->router;
    ONE(0x9e4dc,50); RUN(0xa1834); session_empty_notice(s,115,0x1014);
    s->reply_kind=s->current_kind;
    if(receiving) s->reply_id=s->current_kind==1?s->current_id:s->other_id;
    else {
        unsigned id=s->other_id,packed=0;
        for(unsigned i=0;i<8;i++) { packed|=(id%10)<<(4*i); id/=10; }
        s->reply_id=packed;
    }
}

/* 0x6a6cc */
static void received_end(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    s->monitor_flag=0;
    RUN(PC_IND_OUTPUT1); ONE(PC_TIMER_DETACH_HANDLE,s->alert_timer);
    if(s->monitor!=1) { ONE(PC_TIMER_DETACH_HANDLE,s->monitor_timer); RUN(PC_AUDIO_OUTPUT_OFF); }
    if(!s->monitor || (s->monitor_state!=2 && s->monitor_state!=3)) RUN(PC_AUDIO_CLEAR_GATE2);
    r->reset=0; RUN(0x68a30);
    notice(s,0x1013,p[10],0);
    if(channel(s,1)==1) {
        session_empty_notice(s,2,0x1014);
        if(hang_time(s)) remember_reply(s,1);
    }
    session_resume_watch(s);
    reply_window(s,1);
}

/* 0x69b98 */
static void ready(Session *s)
{
    Router *r=s->router;
    if(s->progress==1 && r->timer[3]!=1) progress(s,1);
    if(s->receiver==1) {
        if(r->waiting==1) session_carrier_notice(s,0);
        session_close_output(s);
    }
    session_stop_receiver(s);
    if(r->scan) RUN(PC_IND_OUTPUT0_250);
    if(r->module==3) { session_prompt(r,12); ONE(PC_IND_OUTPUT0,1); }
    r->guard=1;
    if(s->release_mode==1 || s->release_mode==2) TWO(PC_AUDIO_STREAM_MAP,2,24000);
    if(s->release_mode==1 && r->reset==1) ONE(PC_RF_SET_OPTION,s->audio_option==1);
    if(s->release_mode==2) {
        RUN(PC_AUDIO_SET_GATE0); ONE(PC_AUDIO_STREAM_MAP,3); sp_timer_stop(r,7);
        ONE(0x4beac,2); RUN(0x4a300); r->module=3;
    }
}

/* 0x6b114 */
static void analog_indication(Session *s)
{
    Router *r=s->router;
    if(s->deferred_id || !s->receiver || !s->analog_enabled) return;
    s->secondary_flag=0; if(s->scan.sleep) sp_timer_stop(r,7);
    uint8_t msg[16]={0,5,0,3,1,0,0xd4,4,4,0,0,0,s->link_slot,0,255,255};
    if(s->state) { s->post(msg,sizeof msg); return; }
    sp_timer_stop(r,12); sp_timer_stop(r,5);
    ONE(PC_TIMER_DETACH_HANDLE,s->timer); s->release_mode=2;
    if(s->monitor==1) prompt_stop(s,1);
    scan_transition(s,2); ONE(PC_IND_OUTPUT1,1);
    r->reset=1; r->module=4; s->monitor_flag=1;
    ONE(0x80ed4,s->analog_level);
    msg[10]=16; s->post(msg,sizeof msg);
    TWO(PC_PIN_WRITE,20,1); TWO(PC_AUDIO_STREAM_MAP,2,8000); ONE(PC_AUDIO_STREAM_MAP,3);
    RUN(PC_AUDIO_SET_GATE2);
    r->service(PC_TIMER_ARM_HANDLE,s->monitor_timer,0x55238,150,0);
    session_prompt(r,16);
    if(!s->silent) {
        uint8_t start[12]={0,4,0,3,2,0,16,16,0,0,255,255};
        s->post(start,sizeof start);
    }
    session_signal(s,0x1010);
}

static void restore_channel(Session *s)
{
    Router *r=s->router;
    TWO(PC_RF_SET_TX_FREQ,channel(s,3),channel(s,1)&255);
}

static void voice_finished(Session *s)
{
    Router *r=s->router;
    sp_timer_stop(r,2);
    if(s->release_mode==1) {
        if(s->channel_flag==1) s->channel_flag=0;
        session_resume_watch(s); session_empty_notice(s,1,0x1014);
        if(hang_time(s)) remember_reply(s,0);
        reply_window(s,0);
    } else if(s->release_mode==2) {
        unsigned reason=255;
        if(r->timer[1]==2) { session_prompt(r,11); reason=17; }
        session_end(r,1,reason);
        session_empty_notice(s,1,0x1014);
        if(!channel(s,41)) {
            if(s->alternate) {
                s->channel_flag=0; s->alternate=12;
                if(s->active!=s->secondary) session_reselect(s,s->secondary);
            }
        } else if(s->alternate==2) {
            s->channel_flag=0;
            if(s->silent) s->alternate=11;
            else session_resume_watch(s);
        }
    } else return;
    r->reset=0;
    if(!r->inhibit) s->option=0;
}

/* 0x6def8. The cleanup order differs for each operation. */
static void finished(Session *s)
{
    Router *r=s->router;
    r->guard=r->pending=s->release_state=s->ready=s->resume_ready=s->slot_state=s->secondary_flag=0;
    s->received_color=255;
    RUN(PC_IND_OUTPUT1);
    unsigned op=r->reset;
    switch(op) {
    case 1: case 4: case 5: case 6: case 7: case 13:
        if(s->progress==1 && !s->muted) {
            if(op!=1 && op!=6 && op!=7) restore_channel(s);
            if(op==13) progress(s,0);
            s->progress=r->reset=r->module=0;
            if(op==6 || op==7) {
                restore_channel(s);
                if(r->scan==1) { scan_transition(s,1); return; }
            }
        }
        break;
    case 2:
        if(s->retry_data==1) {
            if(!s->saved_data && !s->ack_pending) break;
            if(r->timer_mode==1) {
                RUN(0x5d5b0); session_signal(s,0x521); sp_timer_start(r,14,240); r->module=1;
            } else {
                if(s->ack_pending) { s->post(s->ack_message,71); s->ack_pending=0; }
                else r->service(PC_QUEUE_POST,0x4cf,s->saved_data,71,r->ccl_thread);
                r->module=3; s->retry_data=0;
            }
            return;
        }
        session_reset_link(s->router);
        break;
    case 10: session_reset_link(s->router); ONE(PC_IND_OUTPUT0_250_ALIAS,1); break;
    case 11:
        s->link_phase=0;
        if(s->progress==1) {
            restore_channel(s); session_dispatch(s,r->selector,0);
            if(r->reset==1) {
                s->progress=0;
                if(s->tx_option) s->call_option=1;
                session_schedule(s);
                r->service(PC_TIMER_ARM_HANDLE,s->alert_timer,0x55074,1000u*s->book->config[89],0);
                return;
            }
        }
        break;
    case 15: {
        unsigned power=channel(s,CHANNEL_POWER);
        s->power_value=s->power_table[power==1?1:power==2?2:0];
        r->module=0; session_reset_link(s->router);
        uint8_t m[13]={0,4,0,3,2,0,0x26,0x13,1,0,1,255,255};
        s->post(m,sizeof m); session_resume_watch(s);
        break;
    }
    }
    if(r->module==1) { RUN(0x5d5b0); return; }
    if(s->hold==1 && !session_restore_power(s)) return;
    RUN(0x68a30);
    if(r->reset==1) voice_finished(s);
    else if(r->reset) session_end(r,1,255);
    if(s->level<=20) { ONE(PC_IND_OUTPUT0_500,1); sp_timer_start(r,19,60000); }
    if(!s->state && r->scan && r->timer[2]!=1) scan_transition(s,4);
    RUN(PC_IND_OUTPUT1); RUN(0x68b28);
}

/* 0x6e58c */
static void acknowledged(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    if(!p[10]) {
        session_prompt(r,9);
        session_result(s,0,p[11],r->reset);
        if(p[11]!=8) finished(s);
        return;
    }
    sp_timer_stop(r,7);
    if(p[10]==1) r->module=s->muted=1;
    else {
        r->module=3; s->secondary_flag=0;
        if(r->reset==1) {
            if(channel(s,26) && !s->alert) {
                sp_timer_start(r,3,s->resume_token);
                if(s->lead_time) sp_timer_start(r,1,s->lead_time>s->resume_token?0:s->resume_token-s->lead_time);
            }
            session_result(s,p[10],p[11],r->reset);
        } else if(r->reset==3 && s->data_address) {
            ONE(DISCARD_MESSAGE,s->data_address); s->data_address=0;
        }
        if(!s->release_state && r->timer_mode==1) s->release_state=1;
    }
    if(r->reset==3) s->slot_seen[0]=1;
}

static void data_status(Session *s,unsigned op,unsigned option,unsigned status,unsigned reason)
{
    uint8_t m[16]={0,4,0,3,1,0,21,16,4,0,op,option,status,reason,255,255};
    s->post(m,sizeof m);
}

void session_control_status(Session *s,unsigned op,unsigned status,unsigned reason)
{
    uint8_t m[18]={0,4,0,3,1,0,28,16,6,0,op,0,status,reason,op==7 && status==1,0,255,255};
    session_confirm(s,op==13?0x132b:0x1280,status==1);
    s->post(m,sizeof m);
}

static void retry_data(Session *s)
{
    Router *r=s->router;
    if(r->timer_mode==1) {
        if(s->release_state!=1) {
            session_dispatch(s,8,0);
            sp_timer_start(r,6,400); s->schedule_count=0; r->module=1;
        } else if(s->policy) RUN(0x59714);
        else if(s->sync_b==1) {
            session_dispatch(s,r->selector,1); r->module=3;
        } else {
            session_signal(s,0x521); sp_timer_start(r,14,120); r->module=1;
        }
    } else if(!r->timer_mode && channel(s,7)==1) {
        if(s->policy) return;
        if(!s->ready || (s->sync_a==1 && s->sync_b==1 && s->ready==1)) {
            session_dispatch(s,r->selector,1); r->module=3;
        } else {
            session_signal(s,0x521); sp_timer_start(r,14,480); r->module=1;
        }
    } else session_dispatch(s,r->selector,1);
}

/* 0x6e81c. Reason 4 decrements before the test, reason 5 tests first. */
static void outcome(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    unsigned op=p[10],option=p[11],status=p[12],reason=p[13];
    int data=op==2 || op==3;
    int control=(op>=4 && op<=7) || op==11 || op==13;
    s->link_flag=0;
    if(status==1) {
        if(op==10) r->reset=0;
        else if(control) {
            session_control_status(s,op,status,op==7?255:reason);
            r->module=0; session_reset_link(s->router);
        } else if(data) {
            if(r->module!=3) session_confirm(s,0x127f,1);
            data_status(s,op,option,status,reason);
            r->module=0; session_reset_link(s->router);
        }
    } else if(reason==4) {
        if(control) {
            session_control_status(s,op,status,4); r->module=0; session_reset_link(s->router);
        } else if(--s->data_saved) retry_data(s);
        else {
            data_status(s,r->reset,option,0,4);
            r->module=0; session_reset_link(s->router); session_clear_alert(s); r->pending=1;
        }
    } else if(reason==5 && data) {
        if(s->data_saved) {
            s->data_saved--; session_post_data(s,r->selector,2);
        } else {
            session_confirm(s,0x127f,0);
            data_status(s,r->reset,option,0,5);
            r->module=0; session_reset_link(s->router); session_clear_alert(s);
        }
    } else if(reason==7) {
        if(r->reset==2 || r->reset==3) {
            session_mode_restore(s->router); data_status(s,op,option,status,7);
            if(r->module==4) { r->module=0; session_reset_link(s->router); }
        }
    } else if(op==7 || op==4 || op==6 || op==11) {
        if(op!=11) session_control_status(s,op,status,reason);
        r->module=0; session_reset_link(s->router);
    }
    if(!data) session_resume_watch(s);
}

static uint32_t word(const uint8_t *p)
{
    return p[0]|p[1]<<8|p[2]<<16|(uint32_t)p[3]<<24;
}

static void put(uint8_t *p,unsigned v)
{
    for(unsigned i=0;i<4;i++) p[i]=v>>(i*8);
}

static unsigned packed(unsigned id)
{
    unsigned v=0;
    for(unsigned i=0;i<8;i++) { v|=(id%10)<<(i*4); id/=10; }
    return v;
}

/* 0x593d0 accepts either the selected contact or a member of the live
 * receive group. Entry numbers refer to physical slots here. */
static int group_match(Session *s,unsigned id)
{
    if(!id) return 0;
    if(s->previous==s->active && s->previous!=255 && s->previous_kind==2 && s->previous_id==id) return 1;
    unsigned key=channel(s,17)&255;
    if(key && key<=CONTACT_COUNT) {
        const uint8_t *p=s->book->config+CONTACT_BASE+(key-1)*CONTACT_SIZE;
        if(p[1]==2 && word(p+18)==id) return 1;
    }
    for(unsigned i=0;i<s->group_count && i<64;i++) if(s->group_ids[i]==id) return 1;
    return 0;
}

/* 0x68398. A changed group sets the caller's change flag. */
static int address(Session *s,unsigned kind,unsigned dst,unsigned src,int *changed)
{
    unsigned id=packed(dst);
    if(kind==1) {
        if(id!=word(s->book->config+82)) return 0;
    } else {
        if(kind==3 || (kind==2 && dst>0xfffcdf)) {
            if(dst<0xfffff0 || dst>0xffffff) return 0;
            id=((dst==0xffffff?10u:dst&15)<<28)|0xaaaaaaa;
        } else if(kind!=2 || !group_match(s,id)) return 0;
        if(id!=s->other_id) *changed=1;
    }
    s->other_id=id; s->current_id=packed(src);
    return 1;
}

static int slot_allowed(Session *s,unsigned slot)
{
    if(s->slot_policy!=2) return 1;
    if(slot==255) {
        if(s->slot_state==1 && !s->router->timer_mode) s->slot_state=0;
        return 1;
    }
    if(s->slot_state==1) return slot==s->link_slot || channel(s,11)!=0;
    return channel(s,7)!=1 || channel(s,2)!=0 || slot==s->link_slot;
}

static unsigned select_slot(Session *s,unsigned slot)
{
    return slot==1 || slot==2 ? slot : channel(s,10)&255;
}

static void receiver_action(Session *s,unsigned action,unsigned mode,unsigned value)
{
    uint8_t m[16]={0,5,0,3,1,0,0xd4,4,4,0,(action<<4)|(mode&15),value,s->link_slot,0,255,255};
    s->post(m,sizeof m);
}

/* 0x6ac98 */
static void incoming(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    if((s->monitor==1 && (s->monitor_state==2 || s->monitor_state==3)) ||
       !s->receiver || !s->analog_enabled) return;
    session_clear_inhibit(s);
    s->secondary_flag=0;
    unsigned slot=p[22],kind=p[20],dst=word(p+10),src=word(p+14);
    if(s->slot_state==1 && slot==s->link_slot && slot<3) s->slot_seen[slot]=0;
    if(s->deferred_id || (r->timer_mode==1 && (r->module==1 || r->module==3)) ||
       !slot_allowed(s,slot)) return;
    int changed=0,promiscuous=(s->scan_flags>>8)==1 && p[19]==1;
    if(!address(s,kind,dst,src,&changed)) {
        if(!promiscuous) return;
        s->other_id=packed(dst); s->current_id=packed(src);
    }
    if(s->state) return;
    if(s->current_kind!=kind && changed && r->module==2) session_end_notice(r,1,1);
    RUN(PC_IND_BOTH_500); if(s->scan.sleep) sp_timer_stop(r,7); ONE(PC_TIMER_DETACH_HANDLE,s->timer);
    s->release_mode=1; sp_timer_stop(r,5);
    s->current_kind=kind; r->reset=p[19];
    if(s->option_enabled==1) s->option=p[18];
    s->call_option=p[21]; s->priority=p[23]; s->link_slot=select_slot(s,slot);
    r->module=4;
    if(r->timer_mode==1 && s->slot_state==1) s->release_state=1;
    if(s->monitor==1) prompt_stop(s,1);
    scan_transition(s,2);
    /* Stopping a prompt may switch channels and clear the receive state. */
    promiscuous=(s->scan_flags>>8)==1 && r->reset==1;
    if(promiscuous) {
        uint8_t m[22]={0,4,0,3,2,0,0x50,19,10};
        put(m+10,packed(dst)); put(m+14,packed(src));
        m[18]=kind; m[19]=p[24]; m[20]=m[21]=255;
        s->post(m,sizeof m);
    }
    unsigned action=promiscuous?s->scan_flags&255:1;
    receiver_action(s,action,s->call_option==1,0);
    if(r->reset==1) {
        if(!action) return;
        uint8_t m[25]={0,4,0,3,1,0,17,16,13};
        put(m+10,s->other_id); put(m+14,s->current_id);
        m[18]=s->option; m[19]=r->reset; m[20]=kind; m[21]=s->call_option;
        m[22]=s->priority; m[23]=m[24]=255;
        s->post(m,sizeof m); s->post(m,sizeof m);
        if(kind>=1 && kind<=3) session_prompt(r,13+kind);
        TWO(PC_PIN_WRITE,20,1); s->monitor_flag=1;
        ONE(0x80ed4,s->digital_level); ONE(PC_IND_OUTPUT1,1);
        if(s->option==1 && s->option_enabled==1) { r->inhibit=2; session_empty_notice(s,2,0x136c); }
    } else if(r->reset!=2 && r->reset!=3) return;
    sp_timer_stop(r,7); sp_timer_stop(r,12);
    if(r->reset==1) {
        TWO(PC_AUDIO_STREAM_MAP,2,8000); ONE(PC_AUDIO_STREAM_MAP,3); RUN(PC_AUDIO_SET_GATE2);
        r->service(PC_TIMER_ARM_HANDLE,s->monitor_timer,0x55238,150,0);
    }
}

static void link_release(Session *s)
{
    Router *r=s->router;
    if(r->module==2 || r->module==4) {
        if(r->module==4) session_clear_alert(s);
        session_end(r,1,255);
    }
    session_prompt(r,0); s->analog_enabled=1; session_clear_inhibit(s);
    uint8_t m[16]={0,5,0,3,1,0,0xd3,4,4,0,0,0,1,0,255,255};
    s->post(m,sizeof m); r->module=0;
    if(r->guard!=1) { session_reset_link(s->router); session_mode_restore(s->router); session_restore_power(s); }
    scan_transition(s,4);
}

void session_link_retry(Session *s)
{
    Router *r=s->router;
    ONE(PC_RF_SET_POWER,s->power_table[1]);
    unsigned decision=0;
    if(s->link_tries) s->link_tries--;
    else if(s->link_checks) { decision=session_admission(s,1); s->link_checks--; }
    else {
        session_confirm(s,0x127a,1); notice(s,0x1019,0,2);
        r->module=0; s->analog_enabled=s->protocol!=3;
        if(!s->attempt_phase) link_release(s);
        session_resume_watch(s); return;
    }
    sp_timer_start(r,11,360);
    if(decision!=2) { s->progress=0; s->muted=4; session_schedule(s); }
}

/* 0x54c64. Save the complete request when a channel switch is needed. */
static void link_request(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    unsigned index=selected_channel(r->scan,s->alternate,s->active,s->secondary,s->scanning)&255;
    unsigned id=channel_query(s->book,index,0);
    if(!id || id==UINT32_MAX || !p[21] || ((r->module&253) && p[20]==1)) {
        session_confirm(s,0x127a,0); return;
    }
    s->secondary_flag=0;
    if(s->alert==1) session_clear_alert(s);
    s->scan_flags=0;
    if(r->module==4) { RUN(PC_IND_OUTPUT1); session_clear_alert(s); }
    else if(r->module==2) RUN(PC_IND_BOTH_500);
    if(!p[20]) {
        if(!r->inhibit) session_prompt(r,0);
        else {
            sp_timer_stop(r,5); sp_timer_stop(r,6); sp_timer_stop(r,14);
            if(s->release_mode==2 && s->receiver==1) {
                session_stop_receiver(s); session_call_control(s,3); session_close_output(s);
                session_signal(s,0x663); ONE(0x5d5b0,1);
            }
            RUN(PC_IND_OUTPUT0_250_ALIAS); session_prompt(r,33); s->power_guard=0;
            link_release(s); session_resume_watch(s);
        }
        session_confirm(s,0x127a,1);
        return;
    }
    if(p[20]==2) {
        s->link_tries=s->link_checks=0;
        if(r->module==1) r->module=0;
        sp_timer_stop(r,11); s->analog_enabled=1; session_mode_restore(s->router);
        sp_timer_stop(r,5); sp_timer_stop(r,6); sp_timer_stop(r,14);
        uint8_t m[16]={0,5,0,3,1,0,0xd3,4,4,0,0,0,1,0,255,255};
        s->post(m,sizeof m);
        return;
    }
    if(p[20]!=1) return;
    if(s->alternate==1) {
        s->alternate=6; s->deferred_id=MSG_LINK_REQUEST; memcpy(s->deferred,p,27);
        session_reselect(s,s->secondary); return;
    }
    ONE(PC_TIMER_DETACH_HANDLE,s->timer);
    if(r->status!=3 || r->guard==1) {
        s->deferred_id=MSG_LINK_REQUEST; memcpy(s->deferred,p,27); return;
    }
    session_reset_link(s->router); s->retry=0; r->inhibit=1; r->reset=10;
    s->link_zone=s->zone; s->link_position=s->position; s->attempts=0; s->power_guard=1;
    if(p[21]==1) {
        ONE(PC_IND_OUTPUT0_250_ALIAS,1); session_prompt(r,29); session_confirm(s,0x127a,1); return;
    }
    if(channel_query(s->book,index,1)!=1) { session_confirm(s,0x127a,0); return; }
    s->link_tries=p[23]; s->link_checks=p[24]; s->protocol=p[21]; s->attempt_phase=p[22];
    s->current_kind=2; s->other_id=s->option=s->packed_link_id=1;
    s->parameter=3; s->current_id=word(p+14);
    unsigned target=p[18]+256u*p[19],next=0;
    while(next<CHANNEL_COUNT && target<=256 && channel_query(s->book,next,0)!=target) next++;
    if(next==CHANNEL_COUNT || target>256) next=UINT16_MAX;
    if(s->monitor==1 && s->monitor_state==2) prompt_stop(s,1);
    if(s->active!=next) {
        s->hold=1; s->deferred_id=MSG_LINK_REQUEST; memcpy(s->deferred,p,27);
        s->zone_copy=s->link_zone; session_reselect(s,next);
    } else session_link_retry(s);
    scan_transition(s,3);
}

static void clear_request(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    if(p[11]==13) { s->retry=0; return; }
    if(p[10]==1) {
        s->monitor_flag=0; RUN(PC_IND_OUTPUT1);
        if(!s->monitor) { ONE(PC_TIMER_DETACH_HANDLE,s->monitor_timer); RUN(PC_AUDIO_OUTPUT_OFF); }
        if(!s->monitor || (s->monitor_state!=2 && s->monitor_state!=3)) RUN(PC_AUDIO_CLEAR_GATE2);
    } else if(s->alert==1) { s->alert=0; ONE(PC_TIMER_DETACH_HANDLE,s->alert_timer); }
    r->pending=1; r->module=0;
    uint8_t m[14]={0,5,0,3,2,0,0xd5,4,2,0,p[10],p[11],255,255};
    s->post(m,sizeof m);
}

/* 0x54394 and 0x549c0 */
static void link_change(Session *s,const uint8_t *p,int reply)
{
    Router *r=s->router;
    unsigned dst=word(p+12),src=word(p+16);
    if(reply) {
        if(r->inhibit!=1 || packed(src)!=s->packed_link_id || packed(dst)!=word(s->book->config+82)) return;
        notice(s,0x1019,1,255);
        sp_timer_stop(r,11); r->module=0; s->analog_enabled=s->protocol!=3;
        if(s->attempt_phase) return;
        link_release(s);
        return;
    }
    if(s->state || (s->monitor==1 && (s->monitor_state==2 || s->monitor_state==3)) ||
       (r->inhibit && r->module==1)) return;
    int changed=0;
    address(s,2,dst,src,&changed);
    if(!slot_allowed(s,p[20])) return;
    if(s->option_enabled==1) r->inhibit=2;
    sp_timer_stop(r,12); sp_timer_stop(r,5); scan_transition(s,2);
    s->link_slot=select_slot(s,p[20]); ONE(PC_IND_OUTPUT0_250_ALIAS,1); session_prompt(r,29);
    if(s->alternate) s->alternate=6;
    r->reset=10; s->muted=4; s->progress=1;
    if(r->timer_mode==1 && !s->slot_state) { restore_channel(s); session_dispatch(s,r->selector,0); }
    uint8_t m[24]={0,4,0,3,1,0,26,16,12};
    put(m+10,packed(dst)); put(m+14,packed(src));
    m[18]=s->active; m[19]=s->active>>8; m[20]=s->zone; m[21]=s->position;
    m[22]=m[23]=255;
    s->post(m,sizeof m);
}

/* 0x6d99c */
static void signalling(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    unsigned slot=p[22],op=p[18],dst=word(p+10),src=word(p+14);
    if(s->slot_state==1 && slot==s->link_slot && slot<3) s->slot_seen[slot]=0;
    if(s->deferred_id || !s->receiver ||
       (s->monitor==1 && (s->monitor_state==2 || s->monitor_state==3)) ||
       !slot_allowed(s,slot) || (s->state==2 && op!=6) ||
       (r->reset && r->reset!=op && p[19]!=1)) return;
    if(s->scan.sleep==1 || r->scan==1) sp_timer_start(r,7,720);
    if(op==12) {
        int changed=0;
        if(address(s,1,dst,src,&changed) || address(s,2,dst,src,&changed))
            sp_timer_start(r,7,720);
        return;
    }
    if(packed(dst)!=word(s->book->config+82) || (s->state && (op<4 || op>6))) return;
    if(r->module==2) { sp_timer_stop(r,5); session_end(r,1,255); }
    ONE(PC_TIMER_DETACH_HANDLE,s->timer); s->release_mode=1; r->reset=op;
    s->current_id=packed(src); s->other_id=packed(dst);
    if(s->option_enabled) s->option=p[19];
    if(op==10) s->packed_link_id=s->other_id;
    if(op==11) {
        uint8_t m[16]={0,4,0,3,2,0,0x3e,19,4,0,0,0,0,0,255,255};
        put(m+10,packed(src)); s->post(m,sizeof m);
        if(!(s->book->config[88]&1)) { session_reset_link(s->router); return; }
        s->link_phase=s->current_kind=1;
        s->current_id=dst; s->other_id=src;
        s->option=s->parameter=s->call_option=0;
        s->target=packed(src);
    } else if(op==13 && !r->scan) s->option=0;
    else if(op!=1 && (op<4 || op>7)) {
        session_mode_restore(s->router); session_reset_link(s->router); sp_timer_start(r,7,720);
        return;
    }
    s->progress=1; s->link_slot=select_slot(s,slot);
    if(op!=13) scan_transition(s,2);
    if(op!=1 && r->timer_mode==1 && !s->slot_state) {
        TWO(PC_RF_SET_TX_FREQ,channel(s,4),channel(s,1)&255);
        session_dispatch(s,r->selector,0);
    } else session_schedule(s);
}

/* 0x6b2f8. The task receives an assembled PDU including its CRC. */
static void received_data(Session *s,const uint8_t *p,unsigned n)
{
    Router *r=s->router;
    unsigned op=p[20],kind=p[21];
    if(op==9) {
        if(!r->timer_mode || p[10]) return;
        s->received_color=p[11];
        if(s->slot_state==1 && s->link_slot==p[25] && p[25]<3) s->slot_seen[p[25]]=0;
        if(channel(s,8)!=p[11] && (!r->reset || r->module!=1)) {
            r->module=0; session_reset_link(s->router);
        }
        return;
    }
    if(s->deferred_id) return;
    unsigned dst=word(p+12),src=word(p+16),size=p[28]+256u*p[29],start=30,seq=0;
    if(size<4 || size>n-30) return;
    size-=4;
    if(op==2) {
        if(size<34) return;
        if(kind==1 && p[60]==191) { r->reset=r->module=0; return; }
        unsigned total=256u*p[32]+p[33];
        if(total<34 || total>size) return;
        seq=p[62]&127;
        if(seq==s->received_sequence) r->reset=0;
        s->received_sequence=seq;
        unsigned skip=total>=38 && !memcmp(p+64,"\r\0\n\0",4)?38:34;
        start+=skip; size=total-skip;
    } else if(op==3) {
        session_watch_request(s,0); session_prompt(r,13);
    }
    scan_transition(s,4);
    if(size>160) size=160;
    if(op==3 && size>=2 && !p[start] && !p[start+1]) { start+=2; size-=2; }
    /* The original scans backwards without checking for an all-zero body. */
    unsigned used=size;
    while(used && !p[start+used-1]) used--;
    uint8_t base[192]={0,4,0,3,p[4],p[5],18,16,180};
    put(base+10,kind==2 || kind==3 ? dst : src);
    base[14]=kind; base[15]=op; base[17]=size;
    memcpy(base+28,p+start,size);
    uint8_t copy[195];
    memcpy(copy,base,sizeof base);
    put(copy+10,kind==3?0x16777215:packed(dst));
    copy[17]=(used+1)&~1u;
    put(copy+188,packed(src));
    copy[192]=s->alternate && s->active==s->primary;
    copy[193]=copy[194]=255;
    s->post(copy,sizeof copy); s->post(base,sizeof base);
    if(kind==1) {
        sp_timer_stop(r,7);
        uint8_t ack[28]={0,5,0,3,1,0,0xd6,4,28,0};
        put(ack+10,dst); put(ack+14,src);
        ack[18]=r->reset; ack[19]=s->current_kind; ack[20]=s->option;
        ack[21]=s->parameter; ack[22]=r->selector; ack[23]=s->link_slot;
        ack[25]=ack[26]=ack[27]=255;
        s->post(ack,sizeof ack);
    }
    r->reset=r->module=0;
    if(kind==1 && op==2) {
        r->reset=2; s->retry_data=1; sp_timer_stop(r,7);
        session_datagram_ack(s,dst,src,seq);
    }
}

/* 0x55c54. Notify the slot monitor or the call-control task. */
static void report_slot(Session *s,unsigned id,unsigned value)
{
    unsigned monitor=id==0x51f;
    uint8_t m[14]={0,monitor?9:5,0,3,monitor?2:1,0,id,id>>8,2,0,value,0,255,255};
    s->post(m,sizeof m);
}

/* 0x6c2a4. Slot one is the second byte of each pair on the wire. */
static void occupancy(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    RUN(0x9e464);
    sp_timer_stop(r,0);
    unsigned slot=s->link_slot;
    if(s->muted!=4 || slot<1 || slot>2) return;
    int match=p[12-slot]==channel(s,8),busy=p[14-slot]==1;
    if(r->timer_mode==1) {
        if(!s->slot_seen[slot] && busy && (s->policy==1 || (s->policy==2 && match))) {
            session_result(s,0,8,r->reset);
            session_reset_link(s->router);
            r->module=0;
        } else session_schedule(s);
    } else if(s->policy==1 ? busy : match) {
        session_result(s,0,8,r->reset);
        session_reset_link(s->router);
    } else session_clear_alert(s);
}

/* 0x5a9ac */
static void slot_acquired(Session *s,unsigned color)
{
    Router *r=s->router;
    s->received_color=color;
    s->resume_ready=1;
    report_slot(s,0x51f,1);
    sp_timer_stop(r,14);
    if(s->ready!=1) return;
    if(r->timer_mode==1) {
        if(s->slot_state!=1 || color!=channel(s,8)) return;
        sp_timer_stop(r,6);
        s->release_state=1;
        if(s->retry_data==1 && (s->saved_data || s->ack_pending)) {
            sp_timer_stop(r,7);
            if(s->ack_pending) { s->post(s->ack_message,71); s->ack_pending=0; }
            else r->service(PC_QUEUE_POST,0x4cf,s->saved_data,71,r->ccl_thread);
            r->module=3;
            s->retry_data=0;
            return;
        }
    }
    if(!s->muted) sp_timer_start(r,7,720);
    else if(s->muted==1) sp_timer_stop(r,7);
    else if(r->reset && r->module==1) session_dispatch(s,r->selector,0);
}

/* 0x5dbf8 */
static void receiver_status(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    s->ready=p[10];
    if(s->ready==1) {
        ONE(PC_IND_OUTPUT1_ALIAS1,1);
        sp_timer_stop(r,12);
        if(r->timer_mode==1 && p[11]==1) {
            sp_timer_start(r,7,r->module==1 && r->reset ? 400 : 720);
            s->slot_state=1;
        } else sp_timer_start(r,7,720);
        return;
    }
    RUN(PC_IND_OUTPUT1_ALIAS1);
    if(!r->module) {
        sp_timer_stop(r,7);
        if(r->scan==1) scan_transition(s,1);
        else session_idle(s);
    } else if(r->module==4) report_slot(s,0x4e9,0);
    report_slot(s,0x51f,0);
    if(r->timer_mode==1) {
        s->release_state=s->resume_ready=s->slot_state=s->muted=0;
        s->slot_seen[1]=s->slot_seen[2]=0;
        s->received_color=255;
    }
}

void session_timeout(Session *s,unsigned slot)
{
    Router *r=s->router;
    if(slot==4) {
        if(r->inhibit) return;
        if(r->module==1 && r->reset && r->timer_mode==1) session_timeout(s,3);
        else if(!r->module) {
            if(r->scan) scan_transition(s,1);
            else if(s->scan.sleep==1) session_idle(s);
            else if(s->alternate==1) session_dual_watch(s);
        }
        return;
    }
    if(!slot || (slot==15 && r->timer_mode!=1)) {
        session_dispatch(s,r->selector,0);
    } else if(slot==1) {
        s->resume_token=s->saved_token;
        session_signal(s,0x4d1);
        if(s->alternate==2) {
            s->alternate=0;
            session_prompt(r,0);
            if(s->channel_flag==1) { s->channel_flag=0; s->active=s->secondary; }
        }
        unsigned delay=channel(s,28);
        if(delay) sp_timer_start(r,4,delay);
    } else if(r->timer_mode==1) {
        if(s->schedule_count<=1) {
            session_dispatch(s,8,0);
            sp_timer_start(r,6,400);
            s->schedule_count++;
            return;
        }
        if(r->reset==10) {
            if(r->inhibit) { notice(s,0x1019,0,11); link_release(s); }
        } else if(r->reset && r->reset!=11 && !s->progress) {
            session_prompt(r,34);
            session_result(s,0,11,r->reset);
        }
        s->alert=0;
        ONE(PC_TIMER_DETACH_HANDLE,s->alert_timer);
        r->module=s->muted=0;
        session_mode_restore(s->router);
        scan_transition(s,4);
        session_signal(s,0x1279);
    }
}

int session_event(Session *s,unsigned id,const uint8_t *p,unsigned n)
{
    Router *r=s->router;
    if(!s->post || !s->book || !s->book->config || s->book->size<CONFIG_SIZE || !p || n<12) return 0;
    switch(id) {
    case 0x520: if(n<14) return 0; occupancy(s,p); break;
    case 0x522: slot_acquired(s,p[10]); break;
    case 0x550: receiver_status(s,p); break;
    case 0x551:
        if(s->ready || p[10]) {
            uint8_t m[14]={0,3,0,4,2,0,0x2d,0x13,2,0,p[10],0,255,255};
            s->post(m,sizeof m);
        }
        break;
    case MSG_LINK_REQUEST: if(n<27) return 0; link_request(s,p); break;
    case 0x1008: clear_request(s,p); break;
    case 0x4dc: if(n<30) return 0; received_data(s,p,n); break;
    case 0x4db: if(n<23) return 0; signalling(s,p); break;
    case 0x4da: if(n<25) return 0; incoming(s,p); break;
    case 0x4e4: case 0x4e5: if(n<21) return 0; link_change(s,p,id==0x4e4); break;
    case 0x4d9: analog_indication(s); break;
    case 0x4dd: acknowledged(s,p); break;
    case 0x4de: received_end(s,p); break;
    case 0x4df:
        if(!p[10] && s->release_mode==2 && r->reset==1) { RUN(0x49828); session_empty_notice(s,2,0x1014); }
        session_end(r,!p[10],p[11]);
        break;
    case 0x4e0: if(n<14) return 0; outcome(s,p); break;
    case 0x4e1: ready(s); break;
    case 0x4e2: finished(s); break;
    case 0x4e6:
        s->received_color=p[10];
        if((s->scan_flags>>8)==1 && !(s->scan_flags&255) && r->module==4) r->module=0;
        if(p[10]==channel(s,8) && s->release_state==1 && s->link_slot==p[11] && p[11]<3)
            s->slot_seen[p[11]]=1;
        break;
    case 0x4eb: {
        if(n<52) return 0;
        uint8_t m[52]={0,4,0,3,2,0,0x4d,0x13,40};
        memcpy(m+10,p+10,42);
        s->post(m,sizeof m);
        break;
    }
    case 0x4ed:
        if(s->deferred_data) {
            s->deferred_data=0;
            s->post(s->saved_indication,sizeof s->saved_indication);
        }
        break;
    default: return 0;
    }
    return 1;
}

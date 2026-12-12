#include "frame_format.h"
#include "service_pc.h"
#include "session.h"
#include <string.h>

static uint32_t word(const uint8_t *p)
{
    return p[0]|(p[1]<<8)|(p[2]<<16)|((uint32_t)p[3]<<24);
}

static void defer(Session *s,unsigned id,const uint8_t *p,unsigned n)
{
    s->deferred_id=id;
    memcpy(s->deferred,p,n);
}

static unsigned field(Session *s,unsigned selector)
{
    return channel_query(s->book,s->active,selector);
}

#define ACTION(fn,a) s->router->service(fn,a,0,0,0)
#define RUN(fn) ACTION(fn,0)

/* 0x5a250 and 0x5a360. The current and requested modes have separate
 * halfwords in the confirmation, even though RAM stores them as bytes. */
void session_mode_notice(Session *s)
{
    uint8_t m[]={0,4,0,3,2,0,48,17,4,0,s->release_mode,0,s->channel_mode,0,255,255};
    s->post(m,sizeof m);
}

void session_mode_restore(Router *r)
{
    Session *s=r->session;
    if(!s || !s->post || !s->book || !s->book->config || s->book->size<=130) {
        r->service(0x5a360,0,0,0,0);
        return;
    }
    if(s->release_mode==s->channel_mode || r->inhibit) return;
    unsigned delay=s->book->config[130]*1000u;
    if(delay) { r->service(PC_TIMER_ARM_HANDLE,s->timer,0x5a2d8,delay,0); return; }
    unsigned mode=field(s,CHANNEL_MODE);
    if(mode>=1 && mode<=4) s->release_mode=s->channel_mode=mode&1?1:2;
    session_mode_notice(s);
}

/* 0x5a1fc. Resolve the stored key before comparing the active index. */
unsigned session_zone_channel(Session *s,unsigned zone,unsigned position)
{
    if(!s->book || !s->book->config || zone>=16 || position>24 || s->book->size<CONFIG_SIZE)
        return 65535;
    const uint8_t *z=s->book->config+10052+zone*50;
    unsigned key=z[2*position]+256u*z[2*position+1];
    if(z[0] && key && key<=256) {
        for(unsigned i=0;i<256;i++) if(channel_query(s->book,i,0)==key) return i;
    }
    return 65535;
}

int session_restore_power(Session *s)
{
    unsigned index=session_zone_channel(s,s->link_zone&255,s->link_position&255);
    unsigned held=s->hold;
    s->hold=0;
    if(index!=s->active && held==1) {
        s->zone_copy=s->link_zone;
        session_reselect(s,index);
        return 0;
    }
    unsigned level=channel_query(s->book,index,CHANNEL_POWER)&255;
    ACTION(PC_RF_SET_POWER,s->power_table[level==1 || level==2?level:0]);
    RUN(PC_RF_CLEAR_GAIN);
    return 1;
}

/* 0x55278 closes the output side of a receive session independently of
 * the sampling timers stopped by 0x5b10c. */
void session_close_output(Session *s)
{
    if(s->router->module==4) {
        s->monitor_flag=0;
        RUN(PC_IND_OUTPUT1);
        if(s->monitor!=1) {
            ACTION(PC_TIMER_DETACH_HANDLE,s->monitor_timer);
            RUN(PC_AUDIO_OUTPUT_OFF);
        }
        if(!s->monitor || (s->monitor_state!=2 && s->monitor_state!=3)) RUN(PC_AUDIO_CLEAR_GATE2);
    }
    s->frame_active=0;
    RUN(PC_AUDIO_CLEAR_GATE1);
    s->receiver=0;
}

/* 0x5a684 emits 0x1104 only for mode 2. */
void session_carrier_notice(Session *s,unsigned value)
{
    if(!s->book || !s->post) { ACTION(0x5a684,value); return; }
    if(field(s,1)!=2) return;
    if(s->carrier_notice==1) ACTION(PC_IND_OUTPUT1_ALIAS1,value==1);
    uint8_t m[]={0,4,0,3,2,0,4,17,2,0,value,0,255,255};
    s->post(m,sizeof m);
}

/* 0x58be4. The original frees the retained guest payload. Caller-owned
 * buffers have no guest address and stay owned by the caller. */
void session_reset_link(Router *r)
{
    Session *s=r->session;
    if(!s || !s->book) { r->service(0x58be4,0,0,0,0); return; }
    r->reset=r->pending=0;
    s->current_kind=255;
    s->priority=s->link_phase=s->muted=s->alert=s->test_option=s->ack_tag=0;
    s->schedule_count=0;
    r->selector=field(s,38);
    s->data_saved=s->data_default;
    sp_timer_stop(r,6);
    if(s->data_address) {
        ACTION(DISCARD_MESSAGE,s->data_address);
        s->data_address=0;
    }
    if(s->data_payload==s->outgoing) s->data_payload=NULL;
}

/* 0x5b10c, selector 1. */
void session_stop_receiver(Session *s)
{
    ACTION(PC_TIMER_DETACH_HANDLE,s->receiver_timer);
    sp_timer_stop(s->router,13);
    sp_timer_stop(s->router,12);
    RUN(PC_AUDIO_CLEAR_GATE1);
    RUN(PC_RF_CLEAR_OUTPUTS);
    s->router->mode=s->receiver_flag=s->router->waiting=0;
}

/* 0x59e74. Report the old module in the control message before the
 * caller continues with a new channel or call. */
void session_clear_alert(Session *s)
{
    Router *r=s->router;
    if(!s->post) {
        RUN(0x59e74);
        return;
    }
    uint8_t msg[14]={0,5,0,3,2,0,0xd5,4,2,0,2,r->reset,255,255};
    if(r->module==3) {
        if(s->alert==1) {
            s->alert=0;
            ACTION(PC_TIMER_DETACH_HANDLE,s->alert_timer);
        }
        msg[10]=0;
    } else if(r->module==4) {
        msg[10]=1;
        s->monitor_flag=0;
        RUN(PC_IND_OUTPUT1);
        if(!s->monitor) {
            ACTION(PC_TIMER_DETACH_HANDLE,s->monitor_timer);
            RUN(PC_AUDIO_OUTPUT_OFF);
        }
        if(!s->monitor || (s->monitor_state!=2 && s->monitor_state!=3)) RUN(PC_AUDIO_CLEAR_GATE2);
    }
    r->module=0;
    s->post(msg,sizeof msg);
}

/* 0x5b1c8 starts reconfiguration. The active channel is still the old one. */
void session_reselect(Session *s,unsigned index)
{
    Router *r=s->router;
    s->requested=index;
    if (s->receiver==1) {
        if (field(s,CHANNEL_MODE)==2) session_signal(s,0x663);
        if (r->waiting==1) session_carrier_notice(s,0);
        session_close_output(s);
    }
    session_stop_receiver(s);
    ACTION(PC_AUDIO_STREAM_MAP,1);
    s->transition=r->module=0;
    session_reset_link(s->router);
    session_clear_alert(s);
    r->pending=1;
    r->status=0;
    r->ready_b=0;
}

/* 0x7c110. The initial lookup uses the first 32 physical records,
 * independently of the current zone. Later calls alternate the pair. */
void session_dual_watch(Session *s)
{
    if(!s->book || !s->book->config || s->book->size<CONFIG_SIZE || !s->post) {
        RUN(0x7c110); return;
    }
    if(!s->alternate) {
        s->primary=s->secondary=65535;
        if(s->active>=CHANNEL_COUNT) return;
        const uint8_t *record=s->book->config+CHANNEL_BASE+CHANNEL_SIZE*s->active;
        unsigned key=record[47]+256u*record[48];
        if(!key) return;
        for(unsigned i=0;i<32;i++) if(channel_query(s->book,i,CHANNEL_ID)==key) {
            s->primary=i;
            break;
        }
        if(s->primary==65535) return;
        s->alternate=1; s->secondary=s->active;
        if(field(s,CHANNEL_MODE)==2 && !field(s,41)) return;
    } else if(s->alternate==1) {
        if(s->active!=s->secondary) { session_reselect(s,s->secondary); return; }
    } else if(s->alternate==3 || s->alternate==7) s->alternate=1;
    else return;
    session_reselect(s,s->primary);
}

/* 0x5c0e4 */
static void change(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    if (s->state==2) return;
    if (s->alert==1) session_clear_alert(s);
    if (r->status!=3 || r->guard==1) {
        defer(s,MSG_CHANNEL_CHANGE,p,18);
        return;
    }
    if (r->scan) scan_transition(s,0);
    if (s->monitor==1) prompt_stop(s,1);
    s->secondary_flag=0;
    ACTION(PC_IND_BOTH,0);
    s->setting=p[10];
    s->zone_copy=s->zone=p[11];
    s->position=p[12];
    s->requested=p[14]|p[15]<<8;
    sp_timer_stop(s->router,12);
    sp_timer_stop(s->router,5);
    sp_timer_stop(s->router,4);
    s->muted=0;
    session_clear_inhibit(s);
    r->inhibit=s->alternate=0;
    s->previous=255;
    session_reselect(s,s->requested);
}

static void destination(Session *s,uint8_t *p)
{
    Router *r=s->router;
    if (r->special) return;
    uint32_t id;
    if (r->module==2) {
        id=s->reply_id;
        p[19]=s->reply_kind;
    } else if (r->module==4) {
        p[19]=s->current_kind;
        id=p[19]==1 ? s->current_id : s->other_id;
    } else if (s->previous!=255 && s->previous==s->active) {
        p[19]=s->previous_kind;
        id=s->previous_id;
    } else return;
    for(unsigned i=0;i<4;i++) p[10+i]=id>>(8*i);
}

/* 0x684a4. 0 permits immediate preparation, 1 selects an intermediate
 * step and 2 rejects this attempt. Selectors are relative to active. */
unsigned session_admission(Session *s,unsigned policy)
{
    Router *r=s->router;
    if (!policy) return 0;
    if (policy==1) {
        if (s->release_mode==2) return !field(s,41) || r->waiting==1 ? 2 : 0;
        if (s->release_mode!=1 || s->ready!=1) return 0;
        if (r->timer_mode==1) {
            if (!s->slot_state) return 2;
            if (s->slot_state!=1) return 0;
        } else if (field(s,7)!=1) return 2;
        return r->module==4 ? 2 : 1;
    }
    if (r->waiting!=1) return 0;
    if (s->release_mode==1 && policy==2) return r->module==4 ? 2 : s->ready==1;
    if (s->release_mode==2 && (policy==3 || policy==4))
        return (r->module==4)==(policy==4) ? 2 : 0;
    return 0;
}

/* 0x591f0 multiplies all eight nibbles by decimal place value, even A..F. */
uint32_t decimal_id(uint32_t packed)
{
    uint32_t result=0;
    for (unsigned i=0;i<8;i++,packed<<=4) result=result*10+(packed>>28);
    return result;
}

static uint32_t reserved_id(uint32_t packed)
{
    if ((packed&0xfffffff)!=0xaaaaaaa) return 0;
    unsigned digit=packed>>28;
    return digit<10 ? 0xfffff0+digit : digit==10 ? 0xffffff : 0;
}

/* 0x6c188 */
void session_schedule(Session *s)
{
    Router *r=s->router;
    if (r->module==1 || r->module==3 || r->module==4) {
        session_clear_alert(s);
    } else if (s->release_mode==2) {
        session_dispatch(s,0,0);
    } else if (!r->guard) {
        if (r->timer_mode!=1 || (s->release_state==1 && s->resume_ready==1)) {
            session_dispatch(s,r->selector,0);
        } else if (s->release_state!=1) {
            session_dispatch(s,8,0);
            sp_timer_start(s->router,6,400);
            s->schedule_count=0;
        } else {
            session_signal(s,0x521);
            sp_timer_start(s->router,14,120);
            r->module=1;
        }
    }
}

/* 0x6c528. Selector 11 always returns zero on this image. */
static void prepare_call(Session *s,uint8_t *p)
{
    Router *r=s->router;
    if (p[18]==1 && r->timer[9]==1) {
        s->retry=0;
        session_result(s,0,255,1);
        session_mode_restore(s->router);
        return;
    }
    destination(s,p);
    uint32_t self=word(s->book->config+82);
    uint32_t target=word(p+10);
    if ((target==self && p[19]==1) || field(s,14)==1) {
        session_call_result(s,1,1);
        session_prompt(s->router,26);
        return;
    }
    unsigned decision=0;
    if (p[20]!=1 && s->retry!=1 && (r->module!=4 || field(s,16))) {
        s->policy=field(s,15);
        decision=session_admission(s,s->policy);
        if (decision==2) {
            session_prompt(s->router,9);
            session_result(s,0,8,p[18]);
            session_mode_restore(s->router);
            if (r->module!=4) scan_transition(s,4);
            if (s->alternate==2) s->alternate=1;
            return;
        }
    }
    sp_timer_stop(s->router,5);
    scan_transition(s,3);
    s->release_mode=1;
    r->reset=p[18];
    s->current_kind=p[19];
    if (s->option_enabled==1) {
        s->option=p[20];
        if (s->option==1) r->inhibit=1;
    }
    s->parameter=p[21];
    s->call_option=p[22];
    s->priority=p[19]==3 ? 1 : p[23];
    s->target=target;
    s->current_id=decimal_id(self);
    if (p[19]==1 || p[19]==2) s->other_id=decimal_id(target);
    else if (p[19]==3) s->other_id=reserved_id(target);
    s->muted=4;
    s->progress=0;
    r->selector=(r->module==2 || r->module==4) && p[19]==1 && p[18]==1 ? 0 : field(s,38);
    s->retry=0;
    if (r->timer_mode==1) RUN(0x6a018);
    if (decision==1) ACTION(0x59714,1);
    else session_schedule(s);
}

static unsigned selected(Session *s)
{
    return selected_channel(s->router->scan,s->alternate,s->active,s->secondary,s->scanning);
}

/* 0x5b830 / 0x5b8fc. Both use 0x1016, but digital replies reserve
 * seven extra bytes. The two FF bytes after call_option stay in place. */
void session_call_result(Session *s,unsigned result,int digital)
{
    if(!s->post) {
        s->router->service(digital?0x5b8fc:0x5b830,result,0,0,0);
        return;
    }
    uint8_t m[23]={0,4,0,3,1,0,0x16,16,digital?11:4,0,result,0,0,s->call_option,
                   255,255,0,0,0,0,0,255,255};
    s->post(m,digital?23:16);
}

/* 0x5b6d0 and 0x5b780 */
void session_empty_notice(Session *s,unsigned type,unsigned id)
{
    if(!s->post) {
        s->router->service(id==0x1014?0x5b6d0:0x5b780,id==0x1014?type:0,0,0,0);
        return;
    }
    const uint8_t m[]={0,4,0,3,type,0,id,id>>8,0,0,255,255};
    s->post(m,sizeof m);
}

/* 0x5b07c */
void session_call_control(Session *s,unsigned command)
{
    if(!s->post) { s->router->service(0x5b07c,command,0,0,0); return; }
    unsigned id=command==2?0x4d7:command==3?0x4d8:0;
    const uint8_t m[]={0,5,0,3,2,0,id,id>>8,0,0,255,255};
    s->post(m,sizeof m);
}

void session_confirm(Session *s,unsigned id,unsigned result)
{
    uint8_t message[13]={0,4,0,3,2,0,id,id>>8,1,0,result,255,255};
    if (s->post) s->post(message,sizeof message);
    else s->router->service(0x5fe78,id,result,0,0);
}

static void save_block(Session *s,const ConfigBlock *block,unsigned flag)
{
    if (s->store)
        s->storage_result=nv_write(s->store,block->key,s->editable+block->offset,block->length);
    else s->router->service(0x841cc,block->key,block->length,0x42591e + block->offset,flag);
}

/* 0x60048. Only a caller-owned RAM copy may be edited. Storage is an
 * observed request. The three values come from the supplied runtime state. */
static void power_request(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    unsigned index=selected(s),value=p[11];
    if (r->inhibit || r->module==3) return session_confirm(s,0x1113,0);
    unsigned id=channel_query(s->book,index,CHANNEL_ID);
    if (!id || id==UINT32_MAX) return session_confirm(s,0x1113,3);
    if (value>2) return session_confirm(s,0x1113,0);
    if (s->alert==1) session_clear_alert(s);
    if (r->inhibit && s->power_guard==1) return;
    if (s->monitor==1) prompt_stop(s,1);
    if (value!=channel_query(s->book,index,CHANNEL_POWER)) {
        ConfigBlock block;
        edit_channel(s->editable,s->book->size,index,CHANNEL_POWER,value,&block);
        s->power_value=s->power_table[value];
        if (p[10]==1) save_block(s,&block,0);
    }
    session_prompt(s->router,value==1 ? 22 : value==2 ? 21 : 20);
    session_confirm(s,0x1113,1);
}

/* 0x6d600. A default analog call carries no destination payload. */
static void analog_call(Session *s)
{
    Router *r=s->router;
    if (s->state==1 || s->state==2 || r->secondary_status==2 ||
        (r->module!=0 && r->module!=3 && r->module!=4)) {
        session_call_result(s,1,0);
        return;
    }
    if (r->module==3) session_call_result(s,112,0);
    session_watch_request(s,0);
    if (s->alternate==1 || s->alternate==12) {
        if (r->status==3) {
            unsigned index=s->channel_flag==1 ? s->primary : s->secondary;
            if ((r->module==4 || (!r->module && r->waiting==1)) && s->channel_flag<=1 &&
                s->active==index && session_admission(s,field(s,15))==2) {
                session_call_result(s,1,0);
                return;
            }
            s->active=index;
            if (field(s,14)) {
                session_prompt(s->router,26);
                session_call_result(s,1,0);
                return;
            }
        }
        s->alternate=2;
        s->reselect=1;
        if (r->status==3) session_reselect(s,s->active);
        s->deferred_id=MSG_ANALOG_CALL;
        return;
    }
    if (field(s,14)) {
        session_prompt(s->router,26);
        session_call_result(s,1,0);
        return;
    }
    ACTION(0x80ed4,s->analog_indicator);
    if (s->alert==1) session_clear_alert(s);
    if (r->timer[9]==1) {
        session_prompt(s->router,9);
        session_result(s,0,8,1);
        if (r->module!=4) scan_transition(s,4);
        return;
    }
    if (s->monitor==1 && (s->monitor_state==2 || s->monitor_state==3)) prompt_stop(s,1);
    ACTION(PC_TIMER_DETACH_HANDLE,s->timer);
    s->retry=0;
    if (r->guard==1 || r->status!=3) {
        s->deferred_id=MSG_ANALOG_CALL;
        return;
    }
    s->policy=field(s,15);
    if (session_admission(s,s->policy)==2) {
        session_prompt(s->router,9);
        session_result(s,0,8,1);
        if (s->alternate==2) s->alternate=1;
        if (r->module!=4) scan_transition(s,4);
        session_mode_restore(s->router);
        return;
    }
    s->release_mode=2;
    r->reset=1;
    s->muted=4;
    s->progress=0;
    session_schedule(s);
}

void session_apply_profile(Session *s,unsigned index,unsigned on)
{
    Router *r=s->router;
    if (s->profile) {
        s->profile_result=apply_profile(s->profile,s->book,s->active,index,on);
        if(s->profile_result && s->profile->group_count<=64) {
            s->group_count=s->profile->group_count;
            memcpy(s->group_ids,s->profile->group,sizeof s->group_ids);
        }
        const uint8_t *out=s->profile->bytes;
        for(unsigned i=0;i<5;i++) s->profile_words[i]=out[4+2*i]+256u*out[5+2*i];
        memcpy(s->live_levels,out+14,20);
        s->level_ref[0][0]=out[15]; s->level_ref[0][1]=out[25];
        s->power_table[0]=out[2]+256u*out[3];
        s->power_table[1]=out[0]+256u*out[1];
        s->power_table[2]=out[74]+256u*out[75];
    } else r->service(0x73620,index,on,0,0);
}

/* 0x601e0. The selector 13 update also issues a block request. The
 * explicit request after the ACK has the same block but a different flag. */
static void permission_request(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    if (r->scan || r->inhibit || (r->module!=0 && r->module!=2))
        return session_confirm(s,0x111c,0);
    unsigned index=selected(s);
    unsigned id=channel_query(s->book,index,CHANNEL_ID);
    if (index>=0xfff1 && (index<=0xfff2 || index==0xffff)) return session_confirm(s,0x111c,0);
    if (!id || id==UINT32_MAX || channel_query(s->book,index,3)==channel_query(s->book,index,4)
        || channel_query(s->book,index,14)==1) return session_confirm(s,0x111c,2);
    if (s->alert==1) session_clear_alert(s);
    if (r->inhibit && s->power_guard==1) return session_confirm(s,0x111c,0);
    if (r->guard==1 || r->status!=3) {
        defer(s,MSG_CHANNEL_PERMISSION,p,14);
        return;
    }
    if (s->monitor==1) prompt_stop(s,1);
    session_clear_alert(s);
    if (r->module==4) session_end(r,1,255);
    if (s->receiver==1) {
        if (r->waiting==1) session_carrier_notice(s,0);
        session_close_output(s);
    }
    session_stop_receiver(s);
    unsigned on=p[10]==1;
    session_prompt(s->router,on ? 38 : 39);
    session_apply_profile(s,index,on);
    r->timer_mode=on ? 2 : 1;
    r->status=on ? 1 : 2;
    ConfigBlock block;
    edit_channel(s->editable,s->book->size,index,13,on,&block);
    save_block(s,&block,1);
    session_confirm(s,0x111c,1);
    save_block(s,&block,0);
}

/* 0x71cfc */
static void scan_request(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    unsigned index=selected(s);
    unsigned id=channel_query(s->book,index,CHANNEL_ID);
    unsigned list=channel_query(s->book,index,35);
    if ((r->module!=0 && r->module!=2) || !id || id==UINT32_MAX)
        return session_confirm(s,0x112a,3);
    if (r->inhibit) return session_confirm(s,0x112a,0);
    if (p[10]==1) {
        if (r->scan) return session_confirm(s,0x112a,1);
        if (!list || list>32) return session_confirm(s,0x112a,0);
    }
    s->scan_flags=0;
    if (s->alert==1) session_clear_alert(s);
    s->secondary_flag=0;
    if (s->alternate==1) {
        s->alternate=5;
        session_reselect(s,s->secondary);
    } else if (r->guard!=1 && r->status==3) {
        if (s->monitor==1) prompt_stop(s,1);
        scan_control(s,p[10]);
        return session_confirm(s,0x112a,1);
    }
    defer(s,MSG_SCAN_REQUEST,p,14);
}

/* 0x6ca28 and 0x6ca58 share one stack frame. The request can be rewritten
 * in place before deferral. A reply to one's own private ID is suppressed. */
static void call(Session *s,uint8_t *p)
{
    Router *r=s->router;
    if (s->state==1 || s->state==2 || r->secondary_status==2 ||
        (r->inhibit==1 && r->module==1)) {
        session_call_result(s,1,1);
        return;
    }
    if (r->module==3) session_call_result(s,112,1);
    session_watch_request(s,0);
    if (r->module==4 && s->current_kind==3) {
        session_call_result(s,1,1);
        return;
    }
    if (s->alert==1) session_clear_alert(s);
    s->attempts++;
    if (s->protocol!=3 || s->attempts>1 || s->attempt_phase!=2) s->analog_enabled=1;
    int switching=s->alternate==1;
    if (switching) {
        if (r->status!=3) {
            s->alternate=2;
            s->reselect=1;
            defer(s,MSG_DIGITAL_CALL,p,26);
            return;
        }
        unsigned selected=s->channel_flag==1 ? s->primary : s->secondary;
        if ((r->module==4 || (!r->module && s->ready==1)) &&
            s->channel_flag<=1 && s->active==selected && session_admission(s,field(s,15))==2) {
            session_result(s,0,8,p[18]);
            return;
        }
        s->active=selected;
    } else if (s->alternate==4 || field(s,14)!=0) {
        if (s->alternate!=4) session_prompt(s->router,26);
        session_call_result(s,1,1);
        return;
    }
    destination(s,p);
    if ((word(p+10)==word(s->book->config+82) && p[19]==1) ||
        (switching && field(s,14)==1)) {
        session_call_result(s,1,1);
        session_prompt(s->router,26);
        if (!switching && r->module!=4) scan_transition(s,4);
        return;
    }
    if (switching) {
        s->alternate=2;
        s->reselect=1;
        session_reselect(s,s->active);
    } else {
        if (s->monitor==1 && (s->monitor_state==2 || s->monitor_state==3)) prompt_stop(s,1);
        ACTION(PC_TIMER_DETACH_HANDLE,s->timer);
        session_clear_inhibit(s);
        if (s->alternate!=6) ACTION(0x80ed4,s->indicator);
        if (s->alternate==6 || (r->guard!=1 && r->busy_ticks>19 && r->status==3)) {
            prepare_call(s,p);
            return;
        }
    }
    defer(s,MSG_DIGITAL_CALL,p,26);
}

/* 0x6a160. A pending call is cancelled without losing a pending channel
 * change. A secondary channel in state 4 or 6 reselects the primary. */
static void release_call(Session *s)
{
    Router *r=s->router;
    if (!r->module && r->timer_mode!=1) {
        session_clear_inhibit(s);
        session_prompt(s->router,0);
        session_empty_notice(s,1,0x1014);
    } else if (r->module==4) {
        if (field(s,CHANNEL_MODE)==1) session_call_result(s,113,1);
        else if (field(s,CHANNEL_MODE)==2) session_call_result(s,113,0);
    }
    if (s->deferred_id) {
        if (s->deferred_id==MSG_ANALOG_CALL || s->deferred_id==MSG_DIGITAL_CALL) s->deferred_id=0;
        if (!r->mode && !r->guard) ACTION(0x5d5b0,0);
        if (r->module==1 || r->module==3) {
            r->module=3;
            sp_timer_stop(s->router,14);
            sp_timer_stop(s->router,6);
            s->muted=0;
            session_signal(s,0x4d1);
        } else scan_transition(s,4);
        return;
    }
    if (r->module==4 || r->reset==11) return;
    if (s->monitor==1) prompt_stop(s,1);
    if (r->timer[15]==1) {
        sp_timer_stop(s->router,14);
        session_reset_link(s->router);
    }
    if (r->reset==1) {
        s->resume_token=r->service(PC_TIMER_SLOT_PERIOD,1,s->thread,0,0);
        sp_timer_stop(s->router,3);
        if (s->saved_token) {
            if (!s->other_token) s->resume_token=s->saved_token;
            else r->service(PC_TIMER_ARM_HANDLE,s->release_timer,0x6837c,0,0);
        }
        sp_timer_stop(s->router,1);
    }
    s->muted=0;
    if (s->release_mode==2) session_signal(s,0x4d1);
    else if (s->release_mode==1) {
        if (!s->release_state && r->timer_mode==1) {
            r->module=0;
            session_reset_link(s->router);
            session_end_notice(r,1,1);
            session_mode_restore(s->router);
            session_empty_notice(s,1,0x1014);
            scan_transition(s,4);
        } else {
            if (!r->module && r->timer_mode==1 && s->release_state==1) session_empty_notice(s,1,0x1014);
            session_signal(s,0x4d1);
        }
    }
    if (s->alternate==4 || s->alternate==6) {
        s->alternate=1;
        session_reselect(s,s->primary);
    }
}

static void submit_ready(Session *s,const uint8_t *p,unsigned category)
{
    Router *r=s->router;
    unsigned op=category==3?3:p[14],kind=category==3?p[14]:1;
    unsigned target=word(p+10),self=word(s->book->config+82);
    if(kind==1 && target==self) {
        if(op==3) session_confirm(s,0x127f,0);
        else session_control_status(s,op,0,9);
        return;
    }
    s->policy=field(s,15);
    unsigned decision=session_admission(s,s->policy);
    if(decision==2) {
        /* A rejected control request has no data record to read. */
        session_result(s,0,8,category==3?p[15]:0);
        session_mode_restore(s->router);
        if(r->module!=4) scan_transition(s,4);
        return;
    }
    sp_timer_stop(r,5); scan_transition(s,3);
    s->release_mode=1; s->current_kind=kind;
    if(kind==1 || kind==2) s->other_id=decimal_id(target);
    else if(kind==3) s->other_id=reserved_id(target);
    if(category==3) {
        s->data_tag=kind; s->data_size=p[17];
        memcpy(s->outgoing,p+28,s->data_size);
        s->data_payload=s->outgoing;
        s->data_address=0;
    }
    s->ack_tag=kind; r->reset=op; s->option=s->parameter=s->call_option=0;
    s->current_id=decimal_id(self); s->muted=4; s->progress=0;
    r->selector=field(s,38);
    if(decision==1) ACTION(0x59714,1);
    else session_schedule(s);
}

/* 0x6d3b8 and 0x6d010. The envelope selects the admission path.
 * Non-data commands take their final operation from payload byte 4. */
static void submit(Session *s,const uint8_t *p,unsigned n,unsigned category)
{
    Router *r=s->router;
    unsigned index=s->alternate?s->secondary:s->active;
    unsigned id=channel_query(s->book,index,CHANNEL_ID);
    if(r->scan || r->inhibit || (r->module&253) || !id || id==UINT32_MAX ||
       channel_query(s->book,index,1)==2) {
        session_confirm(s,category==3?0x127f:category==13?0x132b:0x1280,0);
        return;
    }
    s->secondary_flag=0;
    if(s->alternate==1) {
        if(category==3) {
            s->alternate=3; defer(s,0x1005,p,n);
            if(r->status==3) session_reselect(s,s->secondary);
        } else {
            s->alternate=4; session_reselect(s,s->secondary);
            defer(s,category==7?0x1006:category==13?0x132a:0x1007,p,n);
        }
        return;
    }
    if(s->monitor==1 && (s->monitor_state==2 || s->monitor_state==3)) prompt_stop(s,1);
    ACTION(PC_TIMER_DETACH_HANDLE,s->timer);
    if(r->guard==1 || r->status!=3) {
        defer(s,category==3?0x1005:category==7?0x1006:0x1007,p,n);
        return;
    }
    submit_ready(s,p,category);
}

int session_message(Session *s,uint8_t *p,size_t size,uint32_t address)
{
    (void)address;
    if (!s || !s->router || !s->book || !s->book->config || s->book->size<CONFIG_SIZE ||
        !p || size<8) return 0;
    unsigned id=p[6]|p[7]<<8;
    if((id==0x1005 || id==0x1006 || id==0x1007 || id==0x132a) &&
       p[4]==1 && !p[5] && size>=16 && size<=sizeof s->deferred &&
       (id!=0x1005 || (size>=28 && p[17]<=size-28))) {
        submit(s,p,size,id==0x1005?3:id==0x1006?7:id==0x1007?14:13);
    }
    else if (id==MSG_CHANNEL_CHANGE && size>=18 && p[4]==2 && !p[5]) change(s,p);
    else if (id==MSG_ANALOG_CALL && size>=12 && p[4]==1 && !p[5]) analog_call(s);
    else if (id==MSG_DIGITAL_CALL && size>=26 && p[4]==1 && !p[5]) call(s,p);
    else if (id==MSG_RELEASE_CALL && size>=12 && p[4]==1 && !p[5]) release_call(s);
    else if (id==MSG_CHANNEL_POWER && size>=14 && p[4]==2 && !p[5] && s->editable==s->book->config)
        power_request(s,p);
    else if (id==MSG_CHANNEL_PERMISSION && size>=14 && p[4]==2 && !p[5] && s->editable==s->book->config)
        permission_request(s,p);
    else if (id==0x1118 && size>=12 && p[4]==2 && !p[5]) prompt_request(s,p[10]+256u*p[11]);
    else if (id==0x113b && size>=12 && p[4]==2 && !p[5] && s->editable==s->book->config) {
        s->editable[96]=p[10]==1 && !p[11];
        if(s->editable[96]) session_prompt(s->router,35);
        if(s->store) s->storage_result=nv_write(s->store,504,s->editable+50,100);
        else s->router->service(0x841cc,504,100,0x425950,1);
    }
    else if (id==MSG_SCAN_REQUEST && size>=14 && p[4]==2 && !p[5]) scan_request(s,p);
    else if (id==MSG_SCAN_CALL && size>=12 && p[4]==2 && !p[5]) scan_call_request(s);
    else return 0;
    return 1;
}

/* 0x6ecbc returns one when another reconfiguration must finish first. */
int session_resume(Session *s)
{
    Router *r=s->router;
    uint8_t *p=s->deferred;
    unsigned id=s->deferred_id;
    switch(id) {
    case MSG_ANALOG_CALL: case MSG_DIGITAL_CALL:
        if(s->alternate==2) {
            unsigned next=s->channel_flag==1?s->primary:s->secondary;
            if(next!=s->active) { session_reselect(s,next); return 1; }
        }
        if(id==MSG_ANALOG_CALL) analog_call(s); else prepare_call(s,p);
        break;
    case 0x1005:
        s->alternate=3;
        if((!s->primary_pending && s->active!=s->secondary) ||
           (s->primary_pending && s->active==s->secondary)) {
            session_reselect(s,s->primary_pending?s->primary:s->secondary);
            return 1;
        }
        if(p[17]<=sizeof s->deferred-28) submit_ready(s,p,3);
        s->deferred_id=0;
        break;
    case 0x1006: case 0x1007: case 0x132a:
        submit_ready(s,p,id==0x1006?7:id==0x1007?14:13);
        s->deferred_id=0;
        break;
    case MSG_LINK_REQUEST: session_event(s,id,p,27); break;
    case MSG_SCAN_REQUEST: scan_request(s,p); break;
    case 0x11c6:
        if(!session_serial(s,id,s->deferred,16)) r->service(0x7ab98,0x42e864,2,0,0);
        break;
    case 0x1140:
        if(!session_serial(s,id,s->deferred,34)) ACTION(0x7a1a0,0x42e864);
        break;
    case MSG_MONITOR: session_radio_settings(s,MSG_MONITOR,s->deferred,14); s->deferred_id=0; break;
    case 0x12f5: session_enter_records(s); break;
    case 0x1325: session_radio_settings(s,0x1325,s->deferred,14); break;
    case 0x1360: session_radio_settings(s,0x12ef,s->deferred,16); s->deferred_id=0; break;
    }
    return 0;
}

/* 0x7bfd4 -> 0x69d24. This path addresses the contact array directly. */
void session_primary(Session *s)
{
    if(s->silent==1 || s->primary>=CHANNEL_COUNT) { session_call_result(s,1,1); return; }
    if(channel_query(s->book,s->primary,CHANNEL_MODE)!=1) {
        s->channel_flag=1;
        analog_call(s);
        return;
    }
    unsigned number=channel_query(s->book,s->primary,CONTACT_NUMBER);
    if(!number || number>CONTACT_COUNT) { session_call_result(s,1,1); return; }
    const uint8_t *config=s->book->config;
    const uint8_t *contact=config+CONTACT_BASE+CONTACT_SIZE*(number-1);
    if(!contact[1] || !contact[0]) { session_call_result(s,1,1); return; }
    s->channel_flag=1;
    uint8_t m[26]={0,3,0,4,1,0,1,16,14};
    memcpy(m+10,contact+18,4);
    memcpy(m+14,config+82,4);
    m[18]=1;
    m[19]=contact[1];
    m[22]=!!channel_query(s->book,s->primary,CALL_OPTION);
    m[24]=m[25]=255;
    s->post(m,sizeof m);
}

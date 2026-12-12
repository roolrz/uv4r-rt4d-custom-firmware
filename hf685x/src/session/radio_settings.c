#include "frame_format.h"
#include "service_pc.h"
#include "session.h"
#include <string.h>

#define ONE(fn,a) r->service(fn,a,0,0,0)
#define RUN(fn) ONE(fn,0)

static unsigned selected(Session *s)
{
    return selected_channel(s->router->scan,s->alternate,s->active,s->secondary,s->scanning);
}

static uint32_t read_word(const uint8_t *p)
{
    return p[0]|p[1]<<8|p[2]<<16|(uint32_t)p[3]<<24;
}

static void store_word(uint8_t *p,uint32_t v)
{
    for(unsigned i=0;i<4;i++) p[i]=v>>(8*i);
}

static void save(Session *s,unsigned key,unsigned offset,unsigned length,unsigned flag)
{
    if(s->store) s->storage_result=nv_write(s->store,key,s->editable+offset,length);
    else s->router->service(0x841cc,key,length,0x42591e + offset,flag);
}

static void report_contact(Session *s,unsigned op)
{
    Router *r=s->router;
    uint8_t m[23]={0,4,0,3,2,0,0x75,18,11,0,0,0,255};
    m[21]=m[22]=255;
    if(r->module>=1 && r->module<=4 && (op==1 || op==2) &&
       channel_query(s->book,s->active,0) && channel_query(s->book,s->active,1)!=2) {
        uint32_t first=r->module==3?s->target:s->other_id;
        uint32_t second=r->module==3?read_word(s->editable+82):s->current_id;
        m[10]=1; m[11]=s->current_kind;
        if(op==1 && s->current_kind==3) {
            first=0xaaaaaaaau; m[11]=4; m[12]=1;
        } else if(op==1) {
            for(unsigned i=0;i<CONTACT_COUNT;i++) {
                const uint8_t *entry=s->editable+CONTACT_BASE+CONTACT_SIZE*i;
                if(read_word(entry+18)==first) { m[12]=entry[0]; break; }
            }
        }
        store_word(m+13,first); store_word(m+17,second);
    }
    s->post(m,sizeof m);
}

static unsigned power_save(Session *s,uint8_t *p,unsigned index)
{
    Router *r=s->router;
    if(r->scan || r->inhibit || (r->module&253) || index>=CHANNEL_COUNT) return 0;
    if(!channel_query(s->book,index,0)) return 3;
    s->sleep_override=(*p>>4)==15;
    *p&=15;
    if(*p>10) return 0;
    s->editable[94]=*p;
    save(s,504,50,100,1);
    s->sleep_interval=*p*(70+s->sleep_offset);
    s->sleep_level=*p && *p<=4?3u * (*p):s->codec[94];
    s->scan.sleep=!!*p;
    uint8_t m[14]={0,5,0,3,2,0,255,5,2,0,*p,s->sleep_level,255,0};
    s->post(m,sizeof m);
    return 1;
}

/* 0x5e89c. Disabling the second tone still sends the first pair. */
static void tones(Session *s,int disable)
{
    unsigned index=selected(s);
    uint8_t m[24]={0,7,0,3,2,0,0x64,6,12};
    m[10]=channel_query(s->book,index,19);
    store_word(m+12,channel_query(s->book,index,20));
    if(!disable) {
        m[11]=channel_query(s->book,index,21);
        store_word(m+16,channel_query(s->book,index,22));
        m[20]=1;
    }
    m[21]=m[22]=m[23]=255;
    s->post(m,sizeof m);
}

static void stop_monitor(Session *s)
{
    Router *r=s->router;
    sp_timer_stop(r,12);
    if(s->receiver==1) {
        session_call_control(s,3);
        if(r->waiting==1) session_carrier_notice(s,0);
        session_close_output(s);
        session_signal(s,0x663);
    }
    session_stop_receiver(s);
    r->module=0;
    session_reset_link(s->router);
}

static void monitor_request(Session *s,const uint8_t *message)
{
    Router *r=s->router;
    unsigned op=message[10],ix=selected(s);
    if(r->scan || (op!=1 && op!=255) || r->module==3 || !channel_query(s->book,ix,0) ||
       channel_query(s->book,ix,1)!=2) goto reject;
    if(s->alert==1) session_clear_alert(s);
    if(r->inhibit && s->power_guard==1) goto reject;
    if(op==1 && s->silent==1) goto accept;
    if(s->alternate==1) {
        s->alternate=11; r->channel_update=6;
        session_reselect(s,s->secondary);
        s->deferred_id=MSG_MONITOR;
        memmove(s->deferred,message,14);
        return;
    }
    if(s->alternate==11 && op==255) {
        s->alternate=0; r->channel_update=6;
        session_reselect(s,s->secondary);
        goto accept;
    }
    if(r->guard && r->status==3) goto reject;
    if(s->monitor==1) prompt_stop(s,1);
    stop_monitor(s);
    if(!s->flag_d3) tones(s,op==1);
    s->silent=op==1;
    ONE(0x9e4dc,5); RUN(0xa1834); ONE(0x5d5b0,1);
    session_confirm(s,0x12dd,1);
    if(op==255 && !channel_query(s->book,ix,41)) tones(s,1);
    return;
accept:
    session_confirm(s,0x12dd,1); return;
reject:
    session_confirm(s,0x12dd,0);
}

static void update_tones(Session *s,const uint8_t *message)
{
    Router *r=s->router;
    unsigned index=selected(s),value=message[12]+256u*message[13];
    if(r->module==3 || index>=CHANNEL_COUNT || !channel_query(s->book,index,0) || value>9) {
        session_confirm(s,0x12f0,0);
        return;
    }
    s->ref_select=s->second_reference=0;
    if(s->alert==1) session_clear_alert(s);
    if(s->monitor==1) prompt_stop(s,1);
    sp_timer_stop(r,12);
    if(!value && s->alternate==1 && channel_query(s->book,s->active,41)) {
        s->alternate=12;
        if(channel_query(s->book,s->secondary,1)==2 && channel_query(s->book,s->primary,1)==2 &&
           s->active==s->primary) {
            session_reselect(s,s->secondary);
            s->deferred_id=0x1360;
            memmove(s->deferred,message,16);
            return;
        }
    } else if(value && s->alternate) s->alternate=1;
    for(unsigned i=0;i<32;i++) s->editable[CHANNEL_BASE+67*i+25]=value;
    for(unsigned i=0;i<2;i++) save(s,546+i,CHANNEL_BASE-16+1072*i,1072,0);
    tones(s,!value);
    session_confirm(s,0x12f0,1);
}

static void test_request(Session *s,const uint8_t *message)
{
    Router *r=s->router;
    unsigned ix=selected(s);
    if((int16_t)(message[10]+256u*message[11])>10 || r->scan || r->inhibit || (r->module&253) ||
       !channel_query(s->book,ix,0) || channel_query(s->book,ix,1)!=1) {
        session_confirm(s,0x1326,0); return;
    }
    if(s->alternate==1) {
        s->alternate=6; s->deferred_id=0x1325;
        memmove(s->deferred,message,14);
        session_reselect(s,s->secondary);
        return;
    }
    ONE(PC_TIMER_DETACH_HANDLE,s->timer); session_reset_link(s->router);
    s->test_option=message[10]; s->retry=0; r->reset=15;
    s->current_kind=2; s->other_id=1; s->parameter=3; s->packed_link_id=1;
    s->current_id=read_word(s->editable+82);
    if(s->monitor==1 && s->monitor_state==2) prompt_stop(s,1);
    ONE(PC_RF_SET_POWER,s->power_table[1]);
    s->progress=0; s->muted=4; session_schedule(s);
}

int session_radio_settings(Session *s,unsigned id,uint8_t *message,unsigned size)
{
    if(!s->post || !s->book || !s->editable || s->book->config!=s->editable ||
       s->book->size<CONFIG_SIZE || !message || size<13) return 0;
    Router *r=s->router;
    uint8_t *p=message+10;
    unsigned index=selected(s);
    switch(id) {
    case 0x1274: report_contact(s,p[0]); break;
    case MSG_POWER_SAVE: session_confirm(s,0x127c,power_save(s,p,index)); break;
    case MSG_MONITOR: if(size<14) return 0; monitor_request(s,message); break;
    case 0x12ef: if(size<16) return 0; update_tones(s,message); break;
    case 0x1325: if(size<14) return 0; test_request(s,message); break;
    case 0x1358:
        if(r->module==3 || index>=CHANNEL_COUNT || !channel_query(s->book,index,0) || p[0]>2)
            session_confirm(s,0x1359,0);
        else if(!p[0]) s->ref_select=s->second_reference=0;
        else {
            if(size<19) return 0;
            if(p[0]==1) {
                s->ref_select=1; s->level_ref[1][0]=p[1]; s->level_ref[1][1]=p[2];
                memcpy(s->ref_extra,p+3,4);
            } else {
                s->second_reference=1;
                memcpy(s->ref_secondary,p+1,6);
            }
            session_confirm(s,0x1359,1);
        }
        break;
    case 0x1272: {
        if(size<14) return 0;
        unsigned ok=1;
        if(r->module&253) ok=3;
        else if(!channel_query(s->book,s->active,0) || s->active>=CHANNEL_COUNT) ok=2;
        else if(s->alternate) ok=3;
        else if(channel_query(s->book,s->active,1)!=1) ok=2;
        else if((p[1]&251)>1 || message[8]>34 || message[8]>size-12) ok=4;
        else {
            uint8_t *item=s->editable+164;
            item[0]=p[1]?p[0]:0; item[1]=p[1];
            memset(item+2,0,16); memset(item+18,255,32);
            if(p[1]) {
                item[2]=49; s->item_active=1;
                if(message[8]>2) memcpy(item+18,p+2,message[8]-2);
            }
            s->editable[CHANNEL_BASE+67*s->active+41]=!!p[1];
            r->channel_update=5; RUN(0x5a3c0);
        }
        session_confirm(s,0x1273,ok);
        break;
    }
    default: return 0;
    }
    return 1;
}
/* Direct SP messages from other tasks. These use the level from the
 * controller, distinct from the RSSI byte in receiver notifications. */
static void level_change(Session *s,unsigned id,unsigned value)
{
    Router *r=s->router;
    unsigned update=id==0xe18;
    if(update && ((r->module&253)==1 || s->startup_phase!=3)) return;
    if(update?(s->level<=20 && value>20):value==1) {
        if(update || r->timer[20]==1) RUN(PC_IND_OUTPUT0_500);
        if(r->timer[20]==1) sp_timer_stop(r,19);
    } else if(update?(s->level>20 && value<=20):(value==2 && s->level<=15)) {
        session_prompt(r,17); ONE(PC_IND_OUTPUT0_500,1); sp_timer_start(r,19,60000);
    }
    if(update) {
        s->level=value;
        uint8_t m[]={0,4,0,3,2,0,3,17,2,0,value,0,255,255};
        s->post(m,sizeof m);
    } else session_confirm(s,0x10f7,value);
}

static void level_sample(Session *s)
{
    Router *r=s->router;
    s->sample_pending=0;
    if(s->deferred_id) {
        if(r->busy_ticks>19) { session_resume(s); s->deferred_id=0; }
        return;
    }
    if(r->mode!=2) return;
    if(!r->module) {
        if(!s->ready && !r->waiting) ONE(PC_AUDIO_STREAM_MAP,1);
        if(r->call_phase) return;
    }
    unsigned maximum=0,level=0;
    for(unsigned i=0;i<7;i++) if((s->samples[0][i]&255)>maximum) maximum=s->samples[0][i]&255;
    while(level<4 && maximum>=s->level_limit[level]) level++;
    if(level==s->receiver_flag) return;
    s->receiver_flag=level;
    uint8_t m[]={0,4,0,3,2,0,9,17,2,0,level,0,255,255};
    s->post(m,sizeof m);
}

static void edit_active(Session *s,unsigned field,unsigned value)
{
    ConfigBlock b;
    if(edit_channel(s->editable,s->book->size,s->active,field,value,&b))
        session_save_config(s,b.key,b.offset,b.length,b.flag);
}

static void commit_active(Session *s)
{
    unsigned page=s->active/16;
    if(page<16) session_save_config(s,546+page,10836+page*1072,1072,0);
}

static void replace_tones(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    if(channel_query(s->book,s->active,1)==1) return;
    unsigned field=p[1]?21:19;
    unsigned type=p[2]+256u*p[3],value=p[4]+256u*p[5];
    if(type!=channel_query(s->book,s->active,field) || value!=channel_query(s->book,s->active,field+1)) {
        edit_active(s,21,type); edit_active(s,22,value);
        if(p[0]==1) commit_active(s);
    }
    if(r->guard) return;
    stop_monitor(s);
    tones(s,0);
    ONE(0x9e4dc,1); RUN(0xa1834); ONE(0x5d5b0,1);
}

static int stage_block(Session *s,const uint8_t *p,unsigned n)
{
    Router *r=s->router;
    unsigned key=channel_query(s->book,s->active,0);
    if(r->module || !key || key==UINT32_MAX || channel_query(s->book,s->active,1)==2) {
        session_confirm(s,0x129e,3); return 1;
    }
    if(n<2) return 0;
    unsigned count=p[0]==2?9:p[0]==1 || p[0]==4?160:0;
    if(count+2>n) return 0;
    r->call_phase=p[1];
    if(count) {
        memcpy(count==9?s->short_block:s->long_block,p+2,count);
        s->block_kind=p[0];
        r->service(PC_AUDIO_STREAM_MAP,3,8000,0,0); RUN(PC_AUDIO_SET_GATE2);
    }
    return 1;
}

/* 0x60ab0. Commands 0..3 address two independent mute flags.
 * The last two commands adjust one threshold or the first 32 channels. */
static void monitor_option(Session *s,const uint8_t *message)
{
    Router *r=s->router;
    unsigned ix=selected(s),op=message[10];
    unsigned key=channel_query(s->book,ix,0);
    if(r->scan) return session_confirm(s,0x1138,0);
    if(r->module==3 || !key || key==UINT32_MAX) return session_confirm(s,0x1138,3);
    if(s->alert==1) session_clear_alert(s);
    if(r->inhibit && s->power_guard==1) return;
    if(r->guard && r->status==3) {
        s->deferred_id=0x1132;
        memmove(s->deferred,message,16);
        return;
    }
    if(channel_query(s->book,ix,1)==1) return session_confirm(s,0x1138,2);
    if(s->monitor==1) prompt_stop(s,1);
    stop_monitor(s);
    if(op<4) {
        if(!(op&1)) session_prompt(r,37);
        if(!(op<2?s->silent:s->flag_d3)) tones(s,op&1);
        if(op<2) s->flag_d3=op&1;
        else s->silent=op&1;
    } else if(op==4) {
        uint8_t *v=s->editable+CHANNEL_BASE+67*ix+25;
        *v=*v>=9?0:*v+1;
        session_save_config(s,546+ix/16,10836+1072*(ix/16),1072,0);
    } else if(op==5) {
        for(unsigned i=0;i<32;i++) s->editable[CHANNEL_BASE+67*i+25]=message[12];
        session_save_config(s,546,10836,1072,0);
        session_save_config(s,547,11908,1072,0);
    }
    ONE(0x9e4dc,5); RUN(0xa1834); ONE(0x5d5b0,1);
    session_confirm(s,0x1138,1);
}

/* 0x5b290 and 0x78954. The level is a halfword. Only its low byte
 * remains in the receiver state. */
static void carrier_event(Session *s,unsigned value)
{
    Router *r=s->router;
    if(s->prompt_blocked && r->secondary_status!=4) {
        if(value<=1) session_carrier_notice(s,value);
        return;
    }
    unsigned mode=channel_query(s->book,s->active,1);
    if(!mode || mode>5 || r->module==6 || r->module==3 || r->mode!=2) return;
    r->waiting=value;
    if(mode==2 && !s->silent) {
        uint8_t m[]={0,4,0,3,1,0,0x30,19,2,0,value,255,255,255};
        s->post(m,sizeof m);
    }
    if(value==1) {
        r->service(PC_AUDIO_STREAM_MAP,0,24000,0,0);
        if(r->module<=2 && !s->receiver) {
            sp_timer_stop(r,12);
            RUN(PC_AUDIO_SET_GATE1); s->receiver=1;
            sp_timer_start(r,12,420);
            session_signal(s,0x662);
        }
    } else if(!value) {
        if(mode==2 && s->receiver==1) {
            session_call_control(s,3); session_close_output(s);
            session_signal(s,0x663); r->module=0;
            sp_timer_start(r,12,r->delay);
        }
    } else return;
    session_carrier_notice(s,value);
}

int session_internal(Session *s,unsigned id,const uint8_t *message,unsigned size)
{
    if(!s->post || !s->book || !s->editable || s->book->config!=s->editable ||
       s->book->size<CONFIG_SIZE || !message || size<12) return 0;
    Router *r=s->router;
    const uint8_t *p=message+10;
    unsigned n=size-12;
    switch(id) {
    case 0x69a:
        s->phase_index=(s->phase_index+1)&1;
        if(s->phases[s->phase_index]==1) RUN(0x4e438);
        if(s->phases[s->phase_index]==5) {
            if(s->phase_mode!=4) RUN(0x45c00);
            RUN(0x4e434);
        }
        break;
    case 0xe10: {
        const uint8_t notice[]={0,4,0,3,2,0,255,16,4,0,1,0,0,0,255,255};
        if(s->post) s->post(notice,sizeof notice);
        else RUN(0x55dac);
        s->startup_phase=0;
        RUN(0x5f33c); RUN(0x58160); RUN(0x49350); RUN(0x5c970);
        break;
    }
    case 0xe11:
        if(n<2) return 0;
        carrier_event(s,p[0]+256u*p[1]); break;
    case 0x129a: case 0x129c: {
        if(r->call_phase==3) {
            ONE(PC_AUDIO_STREAM_MAP,4); RUN(PC_AUDIO_CLEAR_GATE2); r->call_phase=0;
        }
        uint8_t m[]={0,3,0,4,2,0,id+1,18,0,0,255,255};
        s->post(m,12); break;
    }
    case 0x12a1: {
        ONE(PC_AUDIO_STREAM_MAP,4); RUN(PC_AUDIO_CLEAR_GATE2);
        uint8_t m[]={0,4,0,3,2,0,0x83,18,2,0,4,1,255,0};
        s->post(m,14); break;
    }
    case 0xe12: level_sample(s); break;
    case 0xe18: case 0x1131:
        if(n<(id==0xe18?2u:1u)) return 0;
        level_change(s,id,p[0]+(id==0xe18?256u*p[1]:0)); break;
    case 0xe19: {
        if(!s->records || n<2) return 0;
        uint8_t *bank=s->records->bank[0];
        unsigned old=bank[2]+256u*bank[3];
        if(s->startup_phase==3 && (old<800 || old>1500) && (p[0]!=255 || p[1]!=255)) {
            memcpy(bank+2,p,2);
            if(s->store) s->storage_result=nv_write(s->store,818,bank,1194);
            else r->service(0x841cc,818,1194,0x42dcfe,1);
        }
        break;
    }
    case 0x100a:
        if(n<2) return 0;
        if(p[1]==1) {
            edit_active(s,26,p[0]);
            s->saved_token=s->resume_token=channel_query(s->book,s->active,26);
            commit_active(s);
        }
        break;
    case 0x100b: if(n<6) return 0; replace_tones(s,p); break;
    case 0x1117: if(n<3) return 0; edit_active(s,37,(uint8_t)(p[2]+1)); break;
    case 0x111e: break;
    case 0x1125: if(n<3) return 0; s->tone_option=p[2]; break;
    case 0x1132:
        if(size<16) return 0;
        monitor_option(s,message); break;
    case 0x1133:
        if(n<2) return 0;
        if(channel_query(s->book,s->active,1)==2 && channel_query(s->book,s->active,5)!=p[1]) {
            session_stop_receiver(s);
            edit_active(s,5,p[1]);
            if(p[1]<4) r->service(PC_RF_SET_WIDTH,p[1]<2?1:3,2,0,0);
            if(p[0]==1) commit_active(s);
            ONE(0x5d5b0,1);
        }
        break;
    case 0x1135:
        if(n<2) return 0;
        r->secondary_status=p[1]==1?4:0;
        ONE(0x5aba4,p[1]==1); break;
    case 0x1282: return stage_block(s,p,n);
    case 0x1294: case 0x1295: {
        if(n<40) return 0;
        uint8_t m[52]={0,4,0,3,2,0,id,id>>8,40};
        memcpy(m+10,p,40); m[50]=m[51]=255;
        s->post(m,sizeof m); break;
    }
    case 0x1296:
        if(!n) return 0;
        if(r->module) session_confirm(s,0x129f,3);
        else if(p[0]==1) {
            if(n<12) return 0;
            memcpy(s->test_bytes,p+2,10);
            r->service(PC_AUDIO_STREAM_MAP,3,8000,0,0); RUN(PC_AUDIO_SET_GATE2);
            r->service(PC_TIMER_ARM_HANDLE,s->monitor_timer,0x55238,150,0);
        } else if(!p[0]) {
            ONE(PC_AUDIO_STREAM_MAP,4); RUN(PC_AUDIO_OUTPUT_OFF); RUN(PC_AUDIO_CLEAR_GATE2);
            session_confirm(s,0x129f,1);
        }
        break;
    case 0x12b1: {
        uint8_t m[22]={0,3,0,4,2,0,0xb0,18,10,0,1};
        memcpy(m+11,s->aux_data,9); m[20]=m[21]=255;
        s->post(m,sizeof m); break;
    }
    default: return 0;
    }
    return 1;
}

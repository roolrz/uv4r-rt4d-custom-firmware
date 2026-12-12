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

static void save_global(Session *s)
{
    if(s->store && s->global_record) {
        uint8_t *record=s->global_record;
        record[3]=s->zone; record[4]=s->position;
        s->storage_result=nv_write(s->store,502,record,26);
    } else s->router->service(0x841cc,502,26,0x42dae6,1);
}

/* 0x64fe0. A channel confirmation can also finish a settings command. */
static void report(Session *s,unsigned ok,unsigned reason)
{
    Router *r=s->router;
    if(s->setting<=1) {
        if(r->channel_update!=5) {
            uint8_t part=s->position+49;
            prompt_speech(s,&part,1);
        }
        s->prompt_busy=1;
        unsigned mode=channel(s,1);
        if(!mode || mode>4) { RUN(PC_IND_BOTH); session_prompt(r,4); }
        else if(s->level<=20) { ONE(PC_IND_OUTPUT0_500,1); sp_timer_start(r,19,60000); }
        save_global(s);
    }
    if(ok==1) save_global(s);
    uint8_t m[18]={0,4,0,3,2,0,1,17,6,0,s->zone,s->position,
                   s->requested,s->requested>>8,ok,reason,255,255};
    static const unsigned replies[]={0,0x1290,0x1292,0x12c5,0x12c7,0x1273};
    if(r->channel_update>=1 && r->channel_update<=5)
        session_confirm(s,replies[r->channel_update],ok==1);
    else if(r->channel_update==6) r->channel_update=0;
    else s->post(m,sizeof m);
    s->post(m,sizeof m);
}

static void put16(uint8_t *p,unsigned value)
{
    p[0]=value; p[1]=value>>8;
}

/* 0x69e60. Enqueue a separate 0x12bf event, without recursive dispatch. */
void session_watch_request(Session *s,unsigned value)
{
    if(!s->post) { s->router->service(0x69e60,value,0,0,0); return; }
    const uint8_t m[]={0,3,0,4,2,0,0xbf,0x12,2,0,value,0,255,255};
    s->post(m,sizeof m);
}

/* 0x7c22c. Clearing alternate before lookup deliberately rebuilds the pair. */
void session_resume_watch(Session *s)
{
    if(!s->router->scan && s->alternate) {
        s->alternate=0; s->active=s->secondary;
        session_dual_watch(s);
    }
}

/* 0x542d8 */
void session_clear_inhibit(Session *s)
{
    Router *r=s->router;
    if(!r->inhibit) return;
    r->inhibit=0;
    s->option=s->link_tries=s->link_checks=s->protocol=s->attempt_phase=s->parameter=0;
    s->current_id=s->other_id=s->attempts=0;
    RUN(PC_RF_CLEAR_GAIN);
    sp_timer_stop(r,11);
}

static void put32(uint8_t *p,unsigned value)
{
    put16(p,value); put16(p+2,value>>16);
}

/* 0x540f8. This field addresses a physical contact, not the compact list. */
static unsigned linked_group(const Codeplug *book,unsigned id)
{
    if(id>CHANNEL_COUNT) return 0;
    for(unsigned i=0;i<CHANNEL_COUNT;i++) if(channel_query(book,i,CHANNEL_ID)==id) {
        unsigned ref=channel_query(book,i,CONTACT_NUMBER);
        if(!ref || ref>CONTACT_COUNT) return 0;
        const uint8_t *p=book->config+CONTACT_BASE+CONTACT_SIZE*(ref-1);
        if(p[1]!=2) return 0;
        return p[18]|p[19]<<8|p[20]<<16|(uint32_t)p[21]<<24;
    }
    return 0;
}

/* 0x54198 builds the 36-byte runtime record from the 26-byte table. */
void session_load_link(Session *s,unsigned index)
{
    const Codeplug *book=s->book;
    if(!book || !book->config || book->size<CONFIG_SIZE) {
        s->router->service(0x54198,index,0,0,0); return;
    }
    uint8_t *out=s->link_record;
    memset(out,0,36);
    unsigned slot=(uint8_t)(channel_query(book,index,30)-1);
    if(slot>=32) return;
    const uint8_t *p=book->config+7168+26*slot;
    if(!p[0] || p[0]>32) return;
    out[0]=p[0]; out[1]=1; out[2]=p[2];
    unsigned id=p[3]+256u*p[4];
    if(!id) id=channel_query(book,index,CHANNEL_ID);
    put16(out+8,id);
    out[10]=p[2]==2?1:p[5]; out[11]=p[2]==2?0:p[6];
    put32(out+16,p[8]); put32(out+20,p[9]);
    out[24]=p[7]; out[25]=1;
    put32(out+28,linked_group(book,id));
    memcpy(out+32,book->config+82,4);
}

static uint8_t policy(Session *s)
{
    return channel(s,7)==1 && !channel(s,CALL_PERMISSION)?4:s->slot_policy;
}

/* 0x558cc, message 0x5fc */
static void configure_call(Session *s)
{
    uint8_t m[20]={0,5,0,3,2,0,0xfc,5,8};
    m[10]=channel(s,1); m[11]=s->config_mode; m[12]=policy(s);
    m[13]=channel(s,2); m[15]=s->config_option; m[16]=channel(s,8);
    if(s->router->status==1) { m[14]=channel(s,10); m[13]=0; }
    else m[14]=(uint8_t)channel(s,10)!=2;
    memset(m+17,255,3);
    s->post(m,sizeof m);
}

/* 0x55478, message 0x624 */
static void configure_digital(Session *s)
{
    uint8_t m[18]={0,9,0,3,2,0,0x24,6,6};
    m[10]=s->config_mode; m[11]=policy(s);
    m[12]=channel(s,2)==2?0:channel(s,2);
    m[13]=channel(s,11)==1 && m[12]==1?0:channel(s,10);
    m[14]=s->config_option; m[15]=channel(s,9);
    m[16]=m[17]=255;
    s->post(m,sizeof m);
}

static void set_tone(uint8_t *p,unsigned tone)
{
    put16(p,tone); put16(p+2,tone>>16);
}

/* 0x555e4. Reverse operation copies the second tone into both slots. */
void session_analog_config(Session *s)
{
    if(!s->book || !s->post) { s->router->service(0x555e4,0,0,0,0); return; }
    uint8_t m[42]={0,7,0,3,2,0,0x60,6,30};
    m[10]=channel(s,1); m[11]=s->config_mode; m[12]=policy(s);
    m[14]=channel(s,10); m[15]=s->config_option;
    put16(m+16,channel(s,5));
    put16(m+36,s->profile_words[1]); put16(m+38,s->profile_words[2]);
    if(channel(s,23)) { m[19]=channel(s,21); set_tone(m+24,channel(s,22)); }
    m[28]=channel(s,25); m[29]=channel(s,24);
    put16(m+32,s->profile_words[3]); put16(m+34,s->profile_words[4]);
    if(s->active<CHANNEL_COUNT && s->book->config && s->book->size>=CONFIG_SIZE)
        m[30]=s->book->config[CHANNEL_BASE+CHANNEL_SIZE*s->active+49];
    if(s->router->status==1 || channel(s,2)==2) {
        m[13]=channel(s,2)!=2; m[18]=m[19]; memcpy(m+20,m+24,4);
    } else {
        m[13]=channel(s,2); m[18]=channel(s,19); set_tone(m+20,channel(s,20));
    }
    m[40]=m[41]=255;
    s->post(m,sizeof m);
}

/* 0x55a24. The band follows RX even on a split channel. */
static void configure_band(Session *s)
{
    Router *r=s->router;
    unsigned rx=channel(s,4),mode=channel(s,1);
    s->low_band=rx<300000000;
    const uint16_t *values=s->band_values[s->low_band];
    unsigned first=values[0],second=values[1];
    const uint8_t *p=NULL;
    if(s->records) p=s->records->bank[s->low_band];
    else if(s->profile) {
        BandList list=s->low_band?s->profile->lower:s->profile->upper;
        if(list.size>=18) p=list.data;
    }
    if(p) { first=p[14]+256u*p[15]; second=p[16]+256u*p[17]; }
    TWO(PC_RF_SET_CORRECTION,second,2); TWO(PC_RF_SET_CORRECTION,first,1);
    r->service(PC_RF_SET_TRIM,second,first,2,0);
    unsigned tx=(r->status==1 || channel(s,2)==2)?rx:channel(s,3);
    TWO(PC_RF_SET_TX_FREQ,tx,mode&255); TWO(PC_RF_SET_RX_FREQ,rx,mode&255);
    ONE(PC_RF_NOOP,s->profile_words[0]);
    unsigned power=channel(s,6),width=channel(s,5);
    s->power_value=s->power_table[power<=2?power:0];
    TWO(PC_RF_SET_WIDTH,width==2 || width==3?3:1,mode==2?2:1);
    RUN(mode==2?PC_RF_ANALOG:PC_RF_DIGITAL);
}

static void reconfigure(Session *s)
{
    Router *r=s->router;
    RUN(0x5a3c0);
    configure_call(s);
    configure_band(s);
    session_analog_config(s);
    configure_digital(s);
}

/* 0x5bdd8. Boot may finish from the final prompt or a ready event. */
void session_start_channel(Session *s)
{
    Router *r=s->router;
    if(!s->post || !s->book || !s->book->config || s->book->size<CONFIG_SIZE) {
        RUN(0x5bdd8); return;
    }
    s->startup_phase=3;
    s->active=s->state?s->stored_channel:session_zone_channel(s,s->zone,s->position);
    TWO(PC_RF_UPDATE_FLAGS,s->state?194:238,1);
    RUN(PC_RF_MARK_STARTED); RUN(PC_IND_OUTPUT1_ALIAS2);
    const uint8_t boot[]={0,4,0,3,2,0,132,18,0,0,255,255};
    s->post(boot,sizeof boot);
    if(s->active<CHANNEL_COUNT) {
        const uint8_t *q=s->book->config+CHANNEL_BASE+CHANNEL_SIZE*s->active;
        if((q[47] || q[48]) && !s->dual_sleep) session_watch_request(s,0);
    }
    unsigned mode=channel(s,CHANNEL_MODE);
    if(mode && mode!=5 && mode!=UINT32_MAX) {
        session_apply_profile(s,s->active,channel(s,2)==2);
        reconfigure(s);
    } else { ONE(PC_IND_BOTH,1); session_prompt(r,4); }
    r->status=3;
    session_apply_level(s,s->option147);
    session_load_link(s,s->active);
    const uint8_t ready[]={0,4,0,3,2,0,0,17,4,0,1,0,0,0,255,255};
    s->post(ready,sizeof ready);
    TWO(PC_PIN_WRITE,20,0);
}

/* 0x65794 */
static void activate(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    if(p[10]!=1) {
        r->status=3; report(s,0,p[11]); return;
    }
    sp_timer_stop(r,5);
    s->active=s->requested;
    if(r->scan!=1 && r->scan!=3) {
        s->zone=s->zone_copy;
        if(!channel(s,1) || !channel(s,0) || channel(s,0)==UINT32_MAX) {
            r->status=3; r->ready_b=0; report(s,0,9); return;
        }
    }
    session_apply_profile(s,s->active,channel(s,2)==2);
    reconfigure(s);
}

static void released(Session *s,const uint8_t *p)
{
    Router *r=s->router;
    if(r->status<=2) {
        r->guard=0;
        if(r->pending==1) {
            r->pending=r->module=0;
            session_stop_receiver(s);
        }
        if(!r->status) activate(s,p);
        else reconfigure(s);
    } else if(!r->pending) {
        if(r->guard==1) return;
        if(s->muted!=4) ONE(0x5d5b0,1);
        else if(r->reset) session_schedule(s);
    } else {
        r->pending=0;
        if(r->reset!=10 && !r->guard) {
            uint8_t m[14]={0,4,0,3,1,0,23,16,2,0,p[10],p[11],255,255};
            s->post(m,sizeof m); session_reset_link(s->router); sp_timer_start(r,12,r->delay);
        }
    }
}

/* 0x58e94 and 0x711e8 */
void session_load_timers(Session *s,unsigned index)
{
    Router *r=s->router;
    r->timer_mode=r->status==1?2:channel_query(s->book,index,2);
    s->resume_token=s->saved_token=channel_query(s->book,index,26);
    s->lead_time=channel_query(s->book,index,27); s->other_token=channel_query(s->book,index,29);
    s->policy=channel_query(s->book,index,15); s->link_slot=channel_query(s->book,index,10); r->selector=channel_query(s->book,index,38);
    s->release_state=s->ready=s->resume_ready=s->slot_state=s->flag_d3=s->silent=0;
    s->received_color=255;
    r->delay=r->scan || s->alternate ? 140 : 70;
    s->scan.sleep=r->delay==70 && s->book->config[94];
}

static void load_channel_state(Session *s)
{
    Router *r=s->router;
    session_load_timers(s,s->active);
    s->scan_flags=0;
    ONE(0x5abf8,!channel(s,41) && channel(s,1)==2);
    session_mode_notice(s);
    if(!r->scan) return;
    if(s->scan.phase==2) {
        r->scan=s->scan.prior_state;
        if(r->scan==4) {
            sp_timer_start(r,8,s->scan.remaining);
            sp_timer_start(r,9,s->scan.priority_hold);
        }
    } else if(s->scan.phase==1) {
        r->scan=1; s->scan.phase=2;
    }
}

static void configured(Session *s)
{
    Router *r=s->router;
    if(r->ready_b!=7) return;
    unsigned mode=channel(s,1);
    s->release_mode=s->channel_mode=mode==1 || mode==3 ? 1 : mode==2 || mode==4 ? 2 : 0;
    if(!r->status) {
        if(!r->scan && !r->inhibit) {
            if(!s->alternate && !s->reselect) report(s,1,255);
            s->reselect=0;
        }
    } else if(r->status<=2) {
        uint8_t m[14]={0,4,0,3,1,0,10,17,2,0,1,255,255,255};
        s->post(m,sizeof m);
    } else if(r->status>=4 && r->status<=11) {
        static const unsigned reply[]={0x1261,0x12b6,0x1263,0x1269,0x128c,0x128e,0x12a9,0x1366};
        if(r->status!=11 && s->active<CHANNEL_COUNT) {
            unsigned page=s->active/16;
            if(s->store) s->storage_result=nv_write(s->store,546+page,
                s->book->config+CHANNEL_BASE-16+page*1072,1072);
            else r->service(0x841cc,546+page,1072,0x428372+page*1072,0);
        }
        session_confirm(s,reply[r->status-4],1);
    }
    r->status=3; s->requested=s->zone_copy=r->module=0;
    load_channel_state(s);
    if(!r->inhibit && r->scan==3) {
        scan_report_channel(s,s->active); ONE(0x5d5b0,1);
    } else RUN(0x68b28);
    if(!r->scan && !r->inhibit && !r->module && !s->setting && r->status==3 && channel(s,34)==1)
        scan_control(s,1);
    switch(s->alternate) {
    case 2: case 3: case 6: case 9:
        if(s->alternate==2 && (s->deferred_id==MSG_ANALOG_CALL || s->deferred_id==MSG_DIGITAL_CALL) && channel(s,15))
            sp_timer_start(r,21,500);
        else if(!session_resume(s)) s->deferred_id=0;
        break;
    case 4: case 5: case 8: case 10: case 11: case 12:
        session_resume(s); s->deferred_id=0; break;
    }
}

int session_control(Session *s,unsigned id,const uint8_t *p,unsigned n)
{
    if(!s || !s->post || !s->book || !s->book->config || s->book->size<CONFIG_SIZE || !p || n<12)
        return 0;
    Router *r=s->router;
    switch(id) {
    case 0x4e3: released(s,p); break;
    case 0x5fb: case 0x623: case 0x65f: case 0x6b0:
        if(id==0x5fb) {
            if(n<16 || s->editable!=s->book->config) return 0;
            memcpy(s->editable+30,p+12,4);
        }
        if(id==0x6b0) sp_timer_stop(r,15);
        r->ready_a|=id==0x5fb?4:id==0x623?2:id==0x65f?1:16;
        if(r->ready_a==23 && !s->startup_phase) session_start_channel(s);
        break;
    case 0x5fd: case 0x625: case 0x661:
        r->ready_b|=id==0x5fd?4:id==0x625?2:1;
        configured(s);
        break;
    case 0x5fe: {
        sp_timer_stop(r,6);
        uint8_t m[16]={0,4,0,3,1,0,22,16,4,0,p[10]==255?0:p[10],p[11],r->reset,s->call_option,255,255};
        s->post(m,sizeof m);
        session_event(s,0x4e2,p,n);
        break;
    }
    default: return 0;
    }
    return 1;
}

/* 0x5ef20 uses wider ranges than the separate parameter banks. */
int channel_frequency(unsigned variant,unsigned hz)
{
    if(variant==0) return hz>=18000000 && hz<=1300000000;
    if(variant==2) return hz>=18000000 && hz<=1300000000 && (hz<=580000000 || hz>=760000000);
    if(variant==3) return hz>=16000000 && hz<=1300000000 && (hz<=560000000 || hz>=740000000);
    return (hz>=134000000 && hz<=174000000) || (hz>=200000000 && hz<=260000000) ||
           (hz>=400000000 && hz<=520000000);
}

static unsigned le_word(const uint8_t *p)
{
    return p[0]|(p[1]<<8)|(p[2]<<16)|((uint32_t)p[3]<<24);
}

/* Edits whose success reply is delayed until all three 0x5fd/625/661
 * indications have arrived. Failure and no-change replies are immediate. */
int session_channel_edit(Session *s,unsigned id,const uint8_t *p,unsigned n)
{
    Router *r=s->router;
    unsigned state;
    switch(id) {
    case 0x1260: state=4; break;
    case 0x1365: state=11; break;
    case 0x12b5: state=5; break;
    case 0x1262: state=6; break;
    case 0x1268: state=7; break;
    case 0x128b: state=8; break;
    case 0x128d: state=9; break;
    case 0x12a8: state=10; break;
    case 0x12b7: state=0; break;
    default: return 0;
    }
    if(!s->post || !s->book || !s->editable || s->book->config!=s->editable ||
       s->book->size<CONFIG_SIZE || !p || n<13 || (state==5 && n<16) ||
       ((state==6 || state==7 || state==10) && n<14)) return 0;
    unsigned index=s->alternate?s->secondary:s->active;
    unsigned result=0;
    if(state==11) {
        index=selected_channel(r->scan,s->alternate,s->active,s->secondary,s->scanning)&255;
        if(r->module==3 || r->module==4 || channel_query(s->book,index,1)!=2 ||
           (s->codec_mode!=2 && s->codec_mode!=3)) goto respond;
        ONE(0x48b14,p[10]); RUN(0x48b48);
        session_apply_profile(s,index,channel_query(s->book,index,2)==2);
        r->status=11; reconfigure(s); return 1;
    }
    if(r->scan || r->inhibit || (r->module!=0 && r->module!=2 && !(state==4 && r->module==4)) ||
       index>=CHANNEL_COUNT)
        goto respond;
    uint8_t *record=s->editable+CHANNEL_BASE+index*CHANNEL_SIZE;
    unsigned mode=channel_query(s->book,index,CHANNEL_MODE);
    if(state!=10 && !channel_query(s->book,index,CHANNEL_ID)) {
        if(state==6 || state==7) result=3;
        goto respond;
    }
    unsigned a=p[10],b=p[11];
    switch(state) {
    case 0:
        if(mode!=1 || (a!=1 && a!=2) || b>1 || n<14 ||
           (a==2 && (n<15 || p[12]>1))) goto respond;
        s->slot_flags[0]=b;
        if(a==2) s->slot_flags[1]=p[12];
        result=1;
        goto respond;
    case 4: {
        if(n<20) return 0;
        unsigned tx=le_word(p+10),rx=le_word(p+14);
        if(!channel_frequency(s->codec_mode,tx) || !channel_frequency(s->codec_mode,rx)) goto respond;
        if(tx==le_word(record+20) && rx==le_word(record+16)) { result=1; goto respond; }
        memcpy(record+20,p+10,4); memcpy(record+16,p+14,4);
        record[7]=tx!=rx;
        if(tx!=rx) record[34]=0;
        break;
    }
    case 5:
        if(a>15 || (p[12]>15 && p[12]!=255) || mode!=1) goto respond;
        record[33]=(a<<4)|(p[12]==255?a:p[12]);
        break;
    case 6:
        if(mode!=2) { result=2; goto respond; }
        if(a>3 || b>3) goto respond;
        if(record[29]==a && record[27]==b) { result=1; goto respond; }
        record[29]=a; record[27]=b; record[30]=record[28]=1;
        break;
    case 7:
        if(mode!=2) { result=2; goto respond; }
        if(!record[29] || !record[27] || !a || a>(record[29]==1?51u:104u)) goto respond;
        /* The first index is written even if validation of the second fails. */
        record[30]=a;
        if(!b || b>(record[27]==1?51u:104u)) goto respond;
        record[28]=b;
        break;
    case 8:
        if((record[36]!=1 && record[36]!=2) || mode==2 || record[7]) {
            result=2; goto respond;
        }
        if(a>1) goto respond;
        record[34]=a;
        break;
    case 9:
        if(mode==2 || (a!=1 && a!=2)) goto respond;
        if(record[34]!=1 && record[7]!=1) { result=2; goto respond; }
        record[36]=a;
        break;
    case 10: {
        unsigned group=a+256*b;
        if(group>56 || (group && !s->editable[6064+34*(group-1)])) goto respond;
        record[37]=group;
        break;
    }
    }
    session_apply_profile(s,index,record[7]==2);
    r->status=state;
    reconfigure(s);
    return 1;
respond:
    session_confirm(s,id+1,result);
    return 1;
}

static unsigned big_word(const uint8_t *p)
{
    return ((unsigned)p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3];
}

static void put_word(uint8_t *p,unsigned value)
{
    for(unsigned i=0;i<4;i++) p[i]=value>>(8*i);
}

static unsigned find_key(Session *s,unsigned key,unsigned limit)
{
    for(unsigned i=0;i<limit;i++) if(channel_query(s->book,i,0)==key) return i;
    return UINT16_MAX;
}

/* 0x66384. Lookup by zone position or the current channel. */
static void channel_details(Session *s,unsigned pos)
{
    const uint8_t *cfg=s->editable;
    unsigned ix=s->active;
    uint8_t m[47];
    memset(m,255,sizeof m);
    memcpy(m,(uint8_t[]){0,4,0,3,2,0,0xa5,18,33,0,0,0},12);
    if(pos) {
        unsigned key=cfg[10052+2*pos]+256u*cfg[10053+2*pos];
        if(!key || (ix=find_key(s,key,256))==UINT16_MAX) {
            s->post(m,45); return;
        }
    } else {
        unsigned key=channel(s,0);
        for(unsigned i=0;i<16;i++)
            if(cfg[10054+2*i]+256u*cfg[10055+2*i]==key) { pos=i+1; break; }
    }
    if(ix>=CHANNEL_COUNT) return;
    const uint8_t *q=cfg+CHANNEL_BASE+CHANNEL_SIZE*ix;
    if(q[2]!=1 && q[2]!=2) return;
    m[10]=pos; m[11]=q[2]; memcpy(m+12,q-16,16);
    if(q[2]==1) {
        m[28]=q[36]; m[29]=q[33]>>4; m[30]=q[34]; m[31]=q[14];
        memcpy(m+32,q+20,4); memcpy(m+36,q+16,4);
        m[40]=q[38]; m[41]=q[8]; m[42]=q[37];
    } else {
        m[8]=35; m[28]=q[24]; memcpy(m+29,q+20,4); memcpy(m+33,q+16,4);
        m[37]=q[32]; m[38]=q[31]; m[39]=q[14];
        m[40]=q[29]; m[41]=q[27]; m[42]=q[30]; m[43]=q[28]; m[44]=q[8];
    }
    s->post(m,m[8]+12);
}

static unsigned dual_channel(Session *s,unsigned pos)
{
    Router *r=s->router;
    unsigned ix=s->alternate?s->secondary:s->active;
    if((s->alternate && s->active==s->primary && (r->module&253)) || r->scan || r->inhibit ||
       r->module==3 || ix>=CHANNEL_COUNT || !channel_query(s->book,ix,0)) return 0;
    uint8_t *pair=s->editable+CHANNEL_BASE+67*ix+47;
    if(!pos) {
        if(s->alternate) {
            s->active=s->secondary;
            s->secondary=s->primary=UINT16_MAX;
            s->alternate=0; s->reselect=1; pair[0]=pair[1]=0;
            if(r->module!=4) session_reselect(s,s->active);
        }
        session_watch_request(s,1); return 1;
    }
    const uint8_t *z=s->editable+10052+s->zone*50+pos*2;
    unsigned key=z[0]+256u*z[1];
    if(!key || key>65534) return 0;
    if(s->alternate) {
        pair[0]=key; pair[1]=key>>8;
        s->primary=key>256?UINT16_MAX:find_key(s,key,256);
    } else {
        if(key==channel(s,0)) return 0;
        session_watch_request(s,0); pair[0]=key; pair[1]=0;
        if(r->module!=4) session_dual_watch(s);
    }
    return 1;
}

static void set_analog(uint8_t *q,const uint8_t *p)
{
    static const uint8_t mode[]={1,2,0,3,4};
    q[24]=p[0]; q[32]=p[2];
    if(p[1]<5) { q[31]=p[1]==1; q[49]=mode[p[1]]; }
    q[29]=p[11]; q[30]=p[12]; q[27]=p[13]; q[28]=p[14];
    q[8]=p[15]; q[14]=p[16];
}

static void set_digital(Session *s,unsigned ix,uint8_t *q,const uint8_t *p)
{
    q[36]=p[0]; q[33]=(p[1]<<4)|p[2]; q[34]=p[3];
    s->previous=ix;
    s->previous_kind=p[12]==1 || p[12]==2?p[12]:3;
    s->previous_id=s->previous_kind==3?0xaaaaaaaau:big_word(p+13);
    q[38]=1; q[37]=p[17]; q[8]=p[18]; q[14]=p[19]; q[41]=p[20];
}

static void switch_mode(Session *s,uint8_t *q,unsigned mode)
{
    if(q[2]==mode) return;
    q[2]=mode; q[3]=0; q[5]=1; q[7]=0; q[25]=s->editable[CHANNEL_BASE+25];
    q[26]=q[15]=q[39]=q[40]=0; q[42]=1;
    if(mode==1) {
        q[4]=q[29]=q[27]=q[31]=q[32]=q[45]=0;
        q[6]=q[24]=q[30]=q[28]=q[44]=1;
    } else {
        q[34]=q[37]=q[41]=q[44]=0;
        q[33]=17; q[36]=q[38]=q[43]=q[45]=1;
    }
}

static unsigned half(const uint8_t *p)
{
    return p[0]+256u*p[1];
}

void session_save_config(Session *s,unsigned key,unsigned offset,unsigned size,unsigned flag)
{
    if(s->store) s->storage_result=nv_write(s->store,key,s->editable+offset,size);
    else s->router->service(0x841cc,key,size,0x42591e + offset,flag);
}

static unsigned assign_slot(Session *s,uint8_t *p)
{
    uint8_t *cfg=s->editable,*zone=cfg+10054+50*p[0];
    unsigned key=half(zone+2*p[1]);
    if(key) return find_key(s,key,256);
    unsigned slot=0,ix=0;
    while(slot<16 && half(zone+2*slot)) slot++;
    if(slot==16) return UINT16_MAX;
    for(;ix<32;ix++) {
        key=half(cfg+CHANNEL_BASE+67*ix);
        if(!key) break;
        unsigned j=0;
        while(j<16 && half(zone+2*j)!=key) j++;
        if(j==16) break;
    }
    if(ix==32) return UINT16_MAX;
    if(!key) {
        uint8_t *q=cfg+CHANNEL_BASE+67*ix;
        key=1;
        while(find_key(s,key,32)!=UINT16_MAX) key++;
        q[0]=key; q[1]=key>>8; q[-16]=key+48;
    }
    zone[2*slot]=key; zone[2*slot+1]=key>>8; p[1]=slot;
    session_save_config(s,545,10036,800,1);
    return ix;
}

/* 0x627d0 / 0x62b80. The zone variants apply mode defaults after the fields. */
static void program_channel(Session *s,unsigned id,uint8_t *p)
{
    Router *r=s->router;
    unsigned digital=id==0x128f;
    const uint8_t *freq=p+(digital?7:6);
    unsigned tx=le_word(freq),rx=le_word(freq+4);
    if(((r->module&253) && r->module!=4) || p[0]>=16 || p[1]>=16 ||
       !channel_frequency(s->codec_mode,tx) || !channel_frequency(s->codec_mode,rx)) goto reject;
    unsigned ix=assign_slot(s,p);
    if(ix>=CHANNEL_COUNT) goto reject;
    uint8_t *q=s->editable+CHANNEL_BASE+67*ix;
    if(digital) {
        q[36]=p[3]; q[33]=(p[4]<<4)|p[5]; q[34]=p[6];
        q[38]=s->editable[1664+22*(uint8_t)(p[15]-1)]?p[15]:1;
        q[37]=p[16]; q[8]=p[17]; q[14]=p[18]; q[41]=p[19];
    } else {
        set_analog(q,p+3);
        q[29]=p[16]; q[30]=p[17]; q[27]=p[14]; q[28]=p[15];
    }
    put_word(q+20,tx); put_word(q+16,rx);
    q[7]=tx!=rx;
    if(tx!=rx) q[34]=0;
    q[43]=1;
    switch_mode(s,q,digital?1:2);
    unsigned page=(digital?ix:s->active)/16;
    if(page<16) session_save_config(s,546+page,10836+1072*page,1072,0);
    if(r->scan) { scan_transition(s,0); session_signal(s,0x110b); }
    uint8_t change[]={0,3,0,4,2,0,0x11,0x11,6,0,2,p[0],p[1]+1,0,ix,0,255,255};
    session_message(s,change,sizeof change,0);
    return;
reject:
    session_confirm(s,id+1,0);
}

int session_tune(Session *s,unsigned id, uint8_t *message,unsigned size)
{
    if(!s || !s->book || !s->editable || s->book->config!=s->editable ||
       s->book->size<CONFIG_SIZE || !s->post || !message || size<13) return 0;
    const uint8_t *p=message+10;
    Router *r=s->router;
    unsigned mode;
    switch(id) {
    case 0x128f: case 0x1291:
        if(size<32) return 0;
        program_channel(s,id,message+10);
        return 1;
    case 0x12a4: channel_details(s,p[0]); return 1;
    case 0x12bb: session_confirm(s,0x12bc,dual_channel(s,p[0])); return 1;
    case 0x12c4: mode=1; break;
    case 0x12c6: mode=2; break;
    default: return 0;
    }
    if(size<(mode==1?31u:29u)) return 0;
    unsigned ix=(s->alternate?s->secondary:s->active)&255;
    unsigned reason=r->scan?5:r->inhibit?6:(r->module&253) && r->module!=4?3:!channel(s,0)?2:0;
    const uint8_t *freq=p+(mode==1?4:3);
    unsigned tx=big_word(freq),rx=big_word(freq+4);
    if(!reason && (!channel_frequency(s->codec_mode,tx) || !channel_frequency(s->codec_mode,rx))) reason=4;
    if(reason) { session_confirm(s,id+1,mode==1?reason:0); return 1; }
    uint8_t *q=s->editable+CHANNEL_BASE+67*ix;
    switch_mode(s,q,mode);
    if(mode==1) set_digital(s,ix,q,p);
    else { set_analog(q,p); s->previous=255; }
    put_word(q+20,tx); put_word(q+16,rx);
    q[7]=tx!=rx;
    if(tx!=rx) q[34]=0;
    q[43]=1;
    if(r->module==4) session_empty_notice(s,2,0x1014);
    s->setting=2; s->alternate=0;
    session_reselect(s,ix);
    return 1;
}

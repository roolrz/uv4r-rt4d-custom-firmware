#include "frame_format.h"
#include "service_pc.h"
#include "session.h"
#include <string.h>

enum { CLOSED=0, OPEN=1, HOLD=2 };
#define CALL(fn,arg) r->service(fn,arg,0,0,0)
#define RUN(fn) CALL(fn,0)

static int has_config(const Session *s)
{
    return s && s->book && s->book->config && s->book->size>=CONFIG_SIZE;
}

static unsigned threshold(const Session *s,unsigned mode)
{
    if(mode!=2) return 1;
    if(s->silent==1 || s->active>=256) return 0;
    return s->book->config[CHANNEL_BASE+67*s->active+25];
}

static unsigned sample(Session *s,unsigned mode)
{
    if(s->book->config[136]==1) return 65535;
    if(mode==3 || mode==4) return 255;
    return s->router->service(0x4c69c,0,0,0,0);
}

static unsigned compare_reference(unsigned signal,unsigned noise,unsigned status,
                                  unsigned a,unsigned b,const uint8_t ref[4])
{
    if(a<=signal && b>=noise && ref[0]>status) return OPEN;
    if(ref[1]>=signal || ref[2]<=noise || ref[3]<status) return CLOSED;
    return HOLD;
}

/* 0x5cd50. Keep the strict and inclusive comparisons separate. A third
 * result breaks a run of samples without changing the current carrier. */
unsigned session_squelch(Session *s,unsigned signal,unsigned noise,unsigned mode)
{
    if(!has_config(s)) return HOLD;
    unsigned step=threshold(s,mode);
    if(step>9) return HOLD;
    unsigned a=step==1?s->level_ref[0][0]:s->live_levels[step];
    unsigned b=step==1?s->level_ref[0][1]:s->live_levels[10+step];
    unsigned ref=s->level_ref[0][1],status=s->sample_status,variant=s->codec_mode;
    unsigned width=mode==2?channel_query(s->book,s->active,5):3;
    unsigned narrow=width==2 || width==3;
    unsigned close_a=(uint16_t)(a-1),close_b=b+2;
    if(variant!=0 && variant!=2 && variant!=3) {
        if(!step) return OPEN;
        if(mode==1) { a=s->level_a; b=s->level_b; }
        else if(mode==2 && signal>=s->live_levels[9]+5u+step/2) {
            if(width==3) b=(uint16_t)((ref>55?ref:56)-step/3);
            else b=(uint16_t)((ref>44?ref:45)-step/2);
        }
        if(signal>=a && noise<=b) return OPEN;
        if(signal<=close_a && noise>=close_b) return CLOSED;
        return noise<=(narrow?54u:44u)?HOLD:CLOSED;
    }
    if(channel_query(s->book,s->active,21)) { b+=2; close_b+=2; }
    unsigned limit=narrow?58:68;
    if(narrow) {
        unsigned tx=channel_query(s->book,s->active,4);
        if(tx>=435125001 && tx<=469974999) signal=(signal+1)&255;
    }
    if(mode==2 && step) {
        unsigned base,extra=6;
        if(ref>55) base=variant==2?ref:s->low_band?58:60;
        else if(variant==2) {
            if(width==3) base=!s->low_band && ref<=45?41:44;
            else base=!s->low_band && ref<=50?47:50;
        } else if(s->low_band) { base=56; extra=8; }
        else base=58;
        limit=(uint16_t)(base-(step+1)/2);
        if(signal>=s->live_levels[9]+step+extra) b=width==3 || variant==2?limit:72;
        limit=(limit+2)&255;
    }
    if(mode==1) {
        if(s->option147<=16) session_apply_level(s,s->option147);
        a=s->level_a; b=s->level_b;
        if(s->ref_select==1)
            return compare_reference(signal,noise,status,a,b,s->ref_extra);
    }
    if(!step) return OPEN;
    if(mode!=1 && s->second_reference==1) {
        const uint8_t *v=s->ref_secondary;
        return compare_reference(signal,noise,status,v[0],v[1],v+2);
    }
    if(signal>=a && noise<=b && status<=(mode==1?54u:9u)) return OPEN;
    if(signal<=close_a && noise>=close_b) return CLOSED;
    return status>(mode==1?60u:22u) || noise>limit?CLOSED:HOLD;
}

/* 0x5d2d8. A pending reconfiguration contributes a zero pair. */
void session_sample(Session *s)
{
    if(!has_config(s) || !s->router || !s->post) return;
    Router *r=s->router;
    if((s->prompt_blocked==1 && r->secondary_status!=4) || r->mode!=2) return;
    unsigned mode=channel_query(s->book,s->active,1)&255;
    unsigned value=sample(s,mode);
    if(value==65535) return;
    unsigned signal=0,noise=0;
    if(!s->deferred_id || (s->deferred_id==MSG_ANALOG_CALL && s->alternate==2)) {
        signal=value&255; noise=(value>>8)&255;
        unsigned result;
        if(!s->transition) result=session_squelch(s,signal,noise,mode);
        else {
            result=RUN(0x4c658);
            if(!threshold(s,mode)) result=OPEN;
        }
        if(result==OPEN && !s->carrier) {
            s->below=0;
            if(++s->above>=(mode==2?10u:1u)) { CALL(0x402c4,1); s->carrier=1; }
        } else if(result==CLOSED) {
            s->above=0;
            if(++s->below>3) {
                s->below=0;
                if(s->carrier==1) { RUN(0x402c4); s->carrier=0; }
            }
        } else s->above=s->below=0;
    }
    r->busy_ticks++;
    if(s->sample_pending==7) {
        uint8_t m[]={0,3,0,3,2,0,18,14,2,0,255,255,255,255};
        s->post(m,14);
        return;
    }
    if(s->sample_pending>7) {
        for(unsigned i=0;i<2;i++) memmove(s->samples[i],s->samples[i]+1,12);
        s->sample_pending=6;
    }
    s->samples[0][s->sample_pending]=signal;
    s->samples[1][s->sample_pending++]=noise;
}

static void suspend_receiver(Session *s)
{
    if(!has_config(s) || !s->router || !s->post) return;
    Router *r=s->router;
    if(s->sleep_interval<50) return;
    sp_timer_stop(r,12); sp_timer_stop(r,7);
    unsigned mode=channel_query(s->book,s->active,1)&255;
    unsigned value=sample(s,mode);
    if(value!=65535 && session_squelch(s,value&255,(value>>8)&255,mode)!=OPEN) session_carrier_notice(s,0);
    if(mode!=2) RUN(PC_IND_OUTPUT1_ALIAS1);
    session_stop_receiver(s);
    if(s->receiver==1) session_close_output(s);
    uint8_t idle[]={0,9,0,3,2,0,31,5,2,0,0,0,255,255};
    s->post(idle,14);
    if(s->ready==1) {
        s->ready=s->resume_ready=s->release_state=s->slot_state=s->muted=0;
        s->received_color=255;
    }
    CALL(PC_AUDIO_STREAM_MAP,1); CALL(PC_AUDIO_STREAM_MAP,6); RUN(0x3e6a4);
    if(s->level>20) RUN(0x4c804);
    CALL(0x48678,s->sleep_interval); CALL(0x5d5b0,3);
    r->sleep_flags=1;
    uint8_t notice[]={0,4,0,3,2,0,136,18,2,0,1,0,255,255};
    s->post(notice,14);
}

/* 0x5d9a0. Re-evaluate sleep after scan, dual-watch or prompt activity. */
void session_idle(Session *s)
{
    if(!has_config(s) || !s->router || !s->post) return;
    Router *r=s->router;
    if(r->secondary_status==2) return;
    if(r->scan) {
        if(r->scan==1 && !r->inhibit) scan_transition(s,1);
        return;
    }
    if(s->monitor) return;
    int idle=r->sleep_flags==9 && !s->prompt_blocked && !r->module && !s->above &&
        !s->deferred_id && !s->muted && s->sleep_enabled==1;
    if(idle && s->alternate==1 && s->active==s->primary && s->dual_sleep==1) {
        suspend_receiver(s); session_reselect(s,s->secondary); return;
    }
    if(!s->link_flag) {
        session_dual_watch(s);
        if(s->alternate==1 || s->alternate==2 || s->alternate==4) return;
    }
    if(idle) { suspend_receiver(s); return; }
    if(r->sleep_flags&8) {
        uint8_t m[]={0,4,0,3,2,0,13,17,0,0,255,255};
        s->post(m,12);
    }
    if(r->timer[8]!=3 && s->scan.sleep==1 && r->module!=3 && r->module!=4)
        sp_timer_start(r,12,r->delay);
}

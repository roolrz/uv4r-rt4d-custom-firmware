#include "service_pc.h"
#include "session.h"
#include "prompts.inc"
#include <string.h>

#define ACTION(fn,a) s->router->service(fn,a,0,0,0)
#define RUN(fn) ACTION(fn,0)

/* 0x5a518. A full queue drops new requests. */
static void enqueue(Session *s,unsigned id)
{
    if(s->prompt_pending<sizeof s->prompt_queue)
        s->prompt_queue[s->prompt_pending++]=id;
}

void prompt_request(Session *s,unsigned id)
{
    if(id<=47) session_prompt(s->router,id);
    else {
        uint8_t token=id;
        prompt_speech(s,&token,1);
    }
}

/* 0x5bf5c, 0x5a544, 0x5cb50. The queue shift does not decrement
 * the pending byte. New playback can reset it before the shift. */
void prompt_stop(Session *s,unsigned reason)
{
    if(s->monitor!=1) return;
    s->monitor=0;
    Router *r=s->router;
    if(!s->monitor_flag) {
        ACTION(PC_TIMER_DETACH_HANDLE,s->monitor_timer);
        RUN(PC_AUDIO_OUTPUT_OFF);
        if(r->module!=3) {
            ACTION(PC_RF_SCRIPT_SPECIAL,5);
            r->service(PC_PIN_WRITE,20,1,0,0);
        }
    }
    if(s->monitor_state==1) {
        ACTION(PC_TIMER_DETACH_HANDLE,s->prompt_timer);
        r->service(PC_PIN_WRITE,255,1,0,0);
        RUN(PC_IND_PULSE);
        s->tone_started=0;
    } else if(s->monitor_state==2 || s->monitor_state==3) {
        if(!s->monitor_flag) RUN(PC_AUDIO_CLEAR_GATE2);
        ACTION(PC_AUDIO_STREAM_MAP,5);
    }
    if(s->monitor_state>=1 && s->monitor_state<=3) {
        s->monitor_state=0;
        s->prompt_repeat=s->part_count=s->part_total=s->part_index=0;
        memset(s->parts,0,sizeof s->parts);
    }
    r->sleep_flags|=1;
    if(s->post) {
        uint8_t msg[14]={0,4,0,3,2,0,5,17,2,0,reason,reason>>8,255,255};
        s->post(msg,sizeof msg);
    } else ACTION(0x5a544,reason);
    if(reason==1) s->prompt_busy=s->prompt_pending=0;
    else if(s->prompt_busy==1 && s->prompt_pending) {
        prompt_request(s,s->prompt_queue[0]);
        memmove(s->prompt_queue,s->prompt_queue+1,9);
        return;
    }
    if(s->startup_phase==1 || s->startup_phase==2) session_start_channel(s);
    session_dual_watch(s);
}

/* Timer callbacks 0x55238 and 0x5c250. */
void prompt_unmute(Session *s)
{
    RUN(PC_AUDIO_OUTPUT_ON);
    if(s->monitor==1 && s->monitor_state==1) ACTION(PC_PIN_WRITE,255);
}

void prompt_tick(Session *s)
{
    Router *r=s->router;
    if(s->monitor_state==2 || s->monitor_state==3) {
        r->service(PC_AUDIO_STREAM_MAP,2,8000,0,0);
        ACTION(PC_AUDIO_STREAM_MAP,3);
        RUN(PC_AUDIO_SET_GATE2);
        return;
    }
    if(s->monitor_state!=1) return;
    if(!s->prompt_repeat) { prompt_stop(s,0); return; }
    if(!s->tone_started) {
        s->frequency=0;
        s->duration=200;
        s->tone_started=1;
    } else {
        if(s->part_index>=64) return;
        PromptPart part=s->parts[s->part_index++];
        uint16_t old=s->frequency;
        s->frequency=part.source;
        s->duration=part.length;
        if(old!=s->frequency) r->service(PC_IND_PULSE,0,s->frequency,s->tone_level&255,0);
    }
    r->service(PC_TIMER_ARM_HANDLE,s->prompt_timer,0x5c250,s->duration,0);
    if(s->part_index>=s->part_count) {
        s->part_index=0;
        if(s->prompt_repeat!=65535) s->prompt_repeat--;
    }
}

/* 0x5c37c. Mode 2 clips use a language-dependent source address and
 * byte count. Token zero supplies the inter-word and trailing silence. */
int prompt_speech(Session *s,const uint8_t *ids,unsigned count)
{
    const uint8_t *cfg=s->book->config;
    if(!ids || !count || count>255 || s->prompt_blocked==1 || s->monitor_flag==1 ||
       !cfg[96] || !cfg[100]) return 0;
    const PromptPart *assets=speech[cfg[110]!=0];
    PromptPart list[64];
    unsigned n=0,mode=0;
    for(unsigned i=0;i<count;i++) {
        unsigned id=ids[i];
        mode=(!id || (id>=49 && id<=76)) ? 2 : 0;
        if(!mode) continue;
        if(n>=63) return 0;
        list[n++]=(PromptPart){assets[0].source,4800};
        if(id<=74 && assets[id].length) list[n++]=assets[id];
    }
    if(!n || (mode && n==64)) return 0;
    if(s->monitor==1 && s->prompt_busy==1) {
        for(unsigned j=0;j<n;j++) enqueue(s,ids[count-1]);
        return 1;
    }
    if(s->monitor==1) prompt_stop(s,1);
    else s->prompt_busy=s->prompt_pending=0;
    if(mode) list[n++]=(PromptPart){assets[0].source,3840};
    s->monitor_state=mode;
    s->monitor=1;
    s->prompt_repeat=1;
    s->part_count=n;
    s->part_total=0;
    for(unsigned j=0;j<n;j++) {
        s->parts[j]=list[j];
        s->part_total+=list[j].length;
    }
    Router *r=s->router;
    r->sleep_flags&=~1u;
    r->service(PC_PIN_WRITE,20,1,0,0);
    r->service(PC_TIMER_ARM_HANDLE,s->monitor_timer,0x55238,250,0);
    prompt_tick(s);
    return 1;
}

/* 0x5c68c. */
void session_prompt(Router *r,unsigned id)
{
    Session *s=r->session;
    if(!s) { r->service(0x5c68c,id,0,0,0); return; }
    const uint8_t *cfg=s->book->config;
    if(s->prompt_blocked==1 || (!cfg[96] && !s->prompt_override)) return;
    if((id==23 || id==24) && (cfg[140]&1)) return;
    if(id>=20 && id<=22 && (cfg[140]&2)) return;
    s->prompt_override=0;
    if(!id || s->monitor!=1) {
        s->prompt_busy=s->prompt_pending=0;
        if(!id) { prompt_stop(s,1); return; }
    } else if(s->prompt_busy==1) {
        enqueue(s,id);
        return;
    } else prompt_stop(s,1);
    unsigned mode=1,repeat=1;
    switch(id) {
    case 2: case 3: if(!cfg[97]) return; break;
    case 13: if(!cfg[103]) return; break;
    case 14: case 15: case 16: if(!(cfg[101]&2)) return; break;
    case 12: {
        unsigned channel=channel_query(s->book,s->active,CHANNEL_MODE);
        if(channel==1 || channel==2) {
            if(!(cfg[102]&(channel==1 ? 2 : 1))) return;
        } else mode=repeat=0;
        break;
    }
    case 4: case 9: case 11: case 26: case 29: case 34: repeat=65535; break;
    case 17: repeat=3; break;
    case 24: repeat=4; break;
    case 30: case 31: case 32: case 38: case 39: mode=repeat=0; break;
    default: if(id>47) mode=repeat=0;
    }
    if(mode!=1 || id>=48 || !tones[id].n) return;
    s->part_count=tones[id].n;
    memcpy(s->parts,tones[id].part,s->part_count*sizeof(PromptPart));
    s->monitor_state=mode;
    s->prompt_repeat=repeat;
    s->monitor=1;
    r->sleep_flags&=~1u;
    if(s->monitor_flag!=1) {
        r->service(PC_PIN_WRITE,20,0,0,0);
        RUN(PC_AUDIO_NOOP);
        r->service(PC_TIMER_ARM_HANDLE,s->monitor_timer,0x55238,150,0);
    }
    prompt_tick(s);
}

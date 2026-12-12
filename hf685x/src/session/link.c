#include "service_pc.h"
#include "session.h"
#include <string.h>

static uint32_t local_id(const Session *s)
{
    uint32_t packed=0;
    for(unsigned i=0;i<4;i++) packed|=(uint32_t)s->book->config[82+i]<<(8*i);
    return decimal_id(packed);
}

/* 0x68c14 through 0x694e0 build variants of the 0x4cf envelope. */
static void post_control(Session *s,unsigned op,unsigned selector,unsigned argument)
{
    if (!s->post) {
        static const unsigned targets[14]={
            [1]=0x68c14,[4]=0x68d78,[5]=0x68eb8,[6]=0x69280,[7]=0x68ff8,
            [8]=0x693c4,[10]=0x546b8,[11]=0x6913c,[13]=0x68ff8
        };
        s->router->service(targets[op],selector,argument,op==7 || op==13 ? op : 0,0);
        return;
    }
    uint8_t message[29]={0,5,0,3,1,0,0xcf,4,17,0};
    uint32_t source=s->current_id;
    if (op!=1) {
        source=local_id(s);
    }
    /* 0x546b8 uses a separate packed ID and fixed control fields. */
    uint32_t destination=op==10 ? decimal_id(s->packed_link_id) : s->other_id;
    for (unsigned i=0;i<4;i++) {
        message[10+i]=destination>>(8*i);
        message[14+i]=source>>(8*i);
    }
    message[18]=op;
    message[19]=op==10 ? 2 : s->current_kind;
    message[20]=op==10 ? 1 : s->option;
    message[21]=op==10 ? 3 : s->parameter;
    message[22]=op==1 ? selector : op!=8 && op!=10;
    message[23]=s->link_slot;
    message[24]=argument;
    message[25]=s->call_option;
    message[26]=op==1 ? s->priority : 0;
    message[27]=message[28]=255;
    s->post(message,sizeof message);
}

/* 0x59660, called with reason 1 on all paths here. */
static void post_release(Session *s)
{
    if (!s->post) {
        s->router->service(0x59660,1,0,0,0);
        return;
    }
    uint8_t msg[15]={0,5,0,3,1,0,0xd0,4,3,0,1,s->link_slot,s->router->reset,255,255};
    s->post(msg,sizeof msg);
}

static void big16(uint8_t *p,unsigned n)
{
    p[0]=n>>8;
    p[1]=n;
}

/* The stock loop consumes complete big-endian words only. */
static unsigned sum_words(unsigned sum,const uint8_t *p,unsigned n)
{
    for (unsigned i=0;i+1<n;i+=2) {
        sum+=256u*p[i]+p[i+1];
        sum=(sum&65535)+(sum>>16);
    }
    return sum;
}

static void datagram(Session *s,uint8_t *ip,const uint8_t *msg,unsigned n)
{
    uint8_t *udp=ip+20;
    int individual=s->current_kind==1;
    ip[0]=0x45;
    big16(ip+2,n+38);
    ip[4]=individual ? 99 : 132;
    ip[5]=s->data_sequence;
    ip[8]=64;
    ip[9]=17;
    ip[12]=12;
    ip[16]=individual ? 12 : 225;
    for(unsigned i=0;i<3;i++) {
        ip[13+i]=msg[16-i];
        ip[17+i]=msg[12-i];
    }
    big16(ip+10,~sum_words(0,ip,20));
    big16(udp,4007);
    big16(udp+2,4007);
    big16(udp+4,n+18);
    big16(udp+8,n+8);
    udp[10]=individual ? 224 : 160;
    udp[12]=s->data_sequence;
    s->data_sequence=128|((s->data_sequence+1)&127);
    udp[13]=4;
    udp[14]=13;
    udp[16]=10;
    unsigned sum=sum_words(0,ip+12,8)+17+n+18;
    sum=(sum&65535)+(sum>>16);
    big16(udp+6,~sum_words(sum,udp,n+18));
}

/* 0x69504. The mailbox length includes the wrapper, but the inner
 * length at offset 8 excludes both the wrapper and the final marker. */
void session_post_data(Session *s,unsigned selector,unsigned argument)
{
    if (!s->post || !s->data_message) {
        s->router->service(0x69504,selector,argument,0,0);
        return;
    }
    unsigned mode=s->data_mode,n=s->data_size;
    unsigned prefix=mode==2 ? 38 : mode==1 ? 2 : 0;
    unsigned size=n+prefix+37;
    if (size>65535 || size>s->data_capacity || (n && !s->data_payload)) return;
    uint8_t *msg=s->data_message;
    memset(msg,0,size);
    msg[1]=5; msg[3]=3; msg[4]=1; msg[6]=0xcf; msg[7]=4;
    msg[8]=n+25; msg[9]=(n+25)>>8;
    uint32_t source=local_id(s);
    for(unsigned i=0;i<4;i++) {
        msg[10+i]=s->other_id>>(8*i);
        msg[14+i]=source>>(8*i);
    }
    msg[19]=s->current_kind; msg[20]=s->option; msg[21]=s->parameter;
    msg[23]=s->link_slot; msg[25]=s->call_option;
    if(mode==1 || mode==3) {
        msg[18]=3; msg[28]=13; msg[29]=10;
    } else if(mode==2) {
        msg[18]=2; msg[28]=s->current_kind==1 ? 3 : 2; msg[29]=4;
    }
    msg[30]=7;
    if(s->current_kind==1 && (selector==1 || mode==1 || mode==2)) {
        msg[30]=s->data_options[mode==1 ? 0 : 1];
        msg[22]=1;
    }
    msg[31]=s->data_tag; msg[32]=1;
    msg[33]=n+prefix; msg[34]=(n+prefix)>>8;
    if(n) memcpy(msg+35+prefix,s->data_payload,n);
    if(mode==2) datagram(s,msg+35,msg,n);
    msg[size-2]=msg[size-1]=255;
    s->router->module=1;
    s->data_saved=s->data_state;
    s->post(msg,size);
}

/* 0x6bca8. Values are protocol operation numbers, not task priorities. */
static void finish_control(Session *s,unsigned op)
{
    Router *r=s->router;
    post_release(s);
    if (op==13) {
        session_signal(s,0x132c);
    } else {
        if (op>=4 && op<=6) {
            unsigned mode=6-op;
            if (op!=6 && mode==s->state) goto done;
            if (mode!=s->state && s->book->config[137]==1) {
                s->state=mode;
                if (mode) s->stored_channel=s->active;
                if (s->store && s->global_record) {
                    uint8_t *record=s->global_record;
                    record[1]=s->state;
                    if (mode) {
                        record[12]=s->stored_channel;
                        record[13]=s->stored_channel>>8;
                    }
                    s->storage_result=nv_write(s->store,502,record,26);
                } else r->service(0x841cc,502,26,0x42dae6,0);
                r->service(0x6bb9c,0,0,0,0);
            }
        }
        session_confirm(s,0x1281,op);
    }
done:
    r->module=3;
    s->muted=0;
}

void session_dispatch(Session *s,unsigned selector,unsigned argument)
{
    Router *r=s->router;
    Service call=r->service;
    sp_timer_stop(s->router,12);
    sp_timer_stop(s->router,7);
    sp_timer_stop(s->router,5);
    if (s->receiver==1) {
        if (r->waiting==1) session_carrier_notice(s,0);
        session_close_output(s);
    }
    session_stop_receiver(s);
    call(PC_AUDIO_STREAM_MAP,4,0,0,0);
    s->muted=4;
    if (selector==8) {
        post_control(s,8,0,0);
        r->module=1;
        return;
    }
    unsigned op=r->reset;
    switch (op) {
    case 1:
        if (s->release_mode==2) session_signal(s,0x4ce);
        else if (s->release_mode==1) {
            if (!s->progress) post_control(s,1,selector,argument);
            else {
                post_release(s);
                s->muted=0;
            }
        }
        r->module=3;
        return;
    case 3:
        session_post_data(s,selector,argument);
        r->module=3;
        s->muted=0;
        if (s->current_kind==1) s->link_flag=1;
        return;
    case 4: case 5: case 6: case 7: case 13:
        if (s->progress) { finish_control(s,op); return; }
        post_control(s,op,selector,argument);
        break;
    case 10:
        if (s->progress) {
            post_release(s);
            r->module=3;
            s->muted=0;
            return;
        }
        if (s->post) {
            /* 0x54638, sent before the 0x4cf control on this path. */
            uint8_t msg[14]={0,4,0,3,1,0,0x19,0x10,2,0,2,255,255,255};
            s->post(msg,sizeof msg);
        } else call(0x54638,2,255,0,0);
        post_control(s,10,0,0);
        break;
    case 11:
        if (!s->progress) { post_control(s,11,selector,argument); break; }
        if (s->link_phase==1 && s->progress==1) {
            if (s->alternate==1) s->alternate=4;
            call(0x9e4dc,100,0,0,0);
            call(0xa1834,0,0,0,0);
            post_release(s);
            r->module=3;
        } else if (!s->link_phase) {
            r->reset=1;
            r->selector=0;
            s->alert=1;
            r->module=0;
        }
        return;
    case 15:
        if (s->progress) { s->muted=0; return; }
        post_control(s,10,0,0);
        break;
    default:
        return;
    }
    r->module=1;
    s->muted=0;
}

/* 0x6b7b4..0x6ba6c. The stock 71-byte response ends with FF FF 00.
 * The odd UDP octet participates in the checksum as a high byte. */
void session_datagram_ack(Session *s,unsigned dst,unsigned src,unsigned sequence)
{
    uint8_t *m=s->ack_message;
    memset(m,0,71);
    m[1]=5; m[3]=3; m[4]=1; m[6]=0xcf; m[7]=4; m[8]=25;
    for(unsigned i=0;i<4;i++) {
        m[10+i]=src>>(8*i);
        m[14+i]=dst>>(8*i);
    }
    m[18]=2; m[19]=m[22]=1; m[23]=s->link_slot;
    m[28]=3; m[29]=4; m[30]=8; m[31]=s->ack_tag; m[32]=1; m[33]=33;
    uint8_t *ip=m+35,*udp=m+55;
    ip[0]=69; ip[3]=33; ip[4]=132; ip[5]=51; ip[8]=64; ip[9]=17;
    ip[12]=ip[16]=12;
    for(unsigned i=0;i<3;i++) {
        ip[13+i]=m[16-i];
        ip[17+i]=m[12-i];
    }
    big16(ip+10,~sum_words(0,ip,20));
    big16(udp,4007); big16(udp+2,4007); udp[5]=13;
    udp[9]=3; udp[10]=191; udp[12]=sequence;
    unsigned sum=sum_words(0,ip+12,8)+30;
    sum=(sum&65535)+(sum>>16);
    sum=sum_words(sum,udp,12)+(sequence<<8);
    big16(udp+6,~((sum&65535)+(sum>>16)));
    m[68]=m[69]=255;
    s->ack_pending=1;
}

/* 0x55074 plus the dedicated 0x5a91c and 0x5b9e4 constructors. */
void session_signal(Session *s,unsigned id)
{
    unsigned target=4,type=1;
    switch(id) {
    case 0x4ce: case 0x4d1: case 0x4d2: target=5; break;
    case 0x662: case 0x663: target=7; type=2; break;
    case 0x622: target=9; type=2; break;
    case 0x521: target=9; break;
    case 0x1010: case 0x1279: break;
    case 0x1106: case 0x1107: case 0x110b: case 0x110d: case 0x132c: type=2; break;
    default: return;
    }
    if(!s->post) {
        if(id==0x521) s->router->service(0x5a91c,0,0,0,0);
        else if(id==0x1279) s->router->service(0x5b9e4,0,0,0,0);
        else s->router->service(0x55074,id,0,0,0);
        return;
    }
    uint8_t m[12]={0,target,0,3,type,0,id,id>>8,0,0,255,255};
    s->post(m,sizeof m);
}

/* 0x6ec0c */
void session_duration(Session *s)
{
    unsigned ms=s->resume_token<s->lead_time?s->resume_token:s->lead_time;
    unsigned seconds=ms/1000;
    uint8_t m[16]={0,4,0,3,1,0,0x1b,16,4,0,s->release_mode,0,seconds,seconds>>8,255,255};
    s->post(m,sizeof m);
}

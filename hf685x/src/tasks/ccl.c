#include "service_pc.h"
#include "ccl.h"
#include <stddef.h>
#include <string.h>
_Static_assert(sizeof(CclState)==0x49c && offsetof(CclState,data)==25 &&
               offsetof(CclState,step)==0x438 && offsetof(CclState,attempts)==0x498,"CCL layout");

#define ONE(fn,a) r->service(fn,a,0,0,0)
#define TWO(fn,a,b) r->service(fn,a,b,0,0)
#define RUN(fn) ONE(fn,0)
static unsigned half(const uint8_t *p) { return p[0]+256u*p[1]; }
static unsigned id24(const uint8_t *p) { return half(p)+65536u*p[2]; }

/* 0x37ad8..0x37df0 and 0x3b380..0x3b648. */
static void post(Router *r,unsigned id,unsigned a,unsigned b)
{
    CclState *s=&r->ccl->state;
    unsigned type=id==0x4e3 || id==0x5fb || id==0x5fd || id==0x5fe ? 2 : 1;
    unsigned n=id==0x4e2 ? 12 : id==0x4e0 ? 16 : id==0x5fb ? 20 : 14;
    uint8_t p[20]={0,3,0,5,type,0,id,id>>8,n-12,0,a,b};
    if(id==0x4de) p[8]=0;
    if(id==0x4e0) {
        p[10]=s->op; p[11]=s->option;
        p[12]=a; p[13]=b;
    }
    if(id==0x5fb) { p[12]=3; p[15]=1; }
    unsigned trailer=id==0x5fb ? 16 : n-2;
    if(id!=0x5fe) p[trailer]=p[trailer+1]=255;
    r->ccl->post(p,n);
}

static void start(Router *r,unsigned slot,unsigned period,uint8_t *flag)
{
    r->service(PC_TIMER_SCHEDULE,slot,period,r->ccl_thread,0);
    *flag=1;
}
static void ready(Router *r,unsigned wait)
{
    post(r,0x4e1,1,0);
    if(wait) { ONE(0x9e4dc,wait); RUN(0xa1834); }
}

/* 0x358f4 resets the transient fields but retains configuration. */
static void reset(Router *r)
{
    CclState *s=&r->ccl->state;
    s->phase=1;
    s->direction=s->slot=s->flag4c9=s->sap=s->confirmed=s->response=0;
    s->op=s->kind=s->option=s->parameter=s->mode=s->step=255;
    s->flag34=s->reason=s->tag=s->expected_blocks=s->headers=s->remaining=0;
    s->source=s->destination=0;
    s->size=s->cursor=s->offset=0;
    s->format=s->width=s->blocks=0;
    s->attempts=s->retries=3;
    s->active=s->closing=s->flag4cb=s->flag4ba=0;
    memset(s->data,0,sizeof s->data);
    memset(s->work,0,sizeof s->work);
    for(unsigned i=0;i<16;i++) TWO(PC_TIMER_CANCEL,i,r->ccl_thread);
    s->timer0=s->timer_ack=s->timer2=s->timer3=s->timer4=s->timer5=s->timer6=s->timer7=0;
    s->timer8=s->timer9=s->timer10=s->timer11=s->timer12=s->timer13=s->timer14=s->timer1=0;
}

/* 0x37df4 consumes the high byte first within each little-endian pair. */
static uint32_t checksum(const uint8_t *data,unsigned n)
{
    uint32_t crc=0;
    for(unsigned i=0;i<n;i++) {
        crc^=(uint32_t)data[i^1]<<24;
        for(unsigned j=0;j<8;j++) crc=(crc<<1)^((crc>>31)*0x04c11db7u);
    }
    return crc;
}

static int packet_data(CclState *s,const uint8_t *p,unsigned n)
{
    if(n<35) return 0;
    unsigned size=half(p+33);
    /* The stock copy index wraps after 255. Reject nonterminating inputs. */
    if(size>255 || size>n-35) return 0;
    unsigned width=p[30]==7 ? 12 : p[30]==8 ? 18 : p[30]==10 ? 24 : 0;
    if(!width || p[22]>1) return 0;
    width-=2*p[22];
    s->flag4c9=p[27]; s->mode=p[28]; s->sap=p[29]; s->format=p[30]; s->tag=p[31];
    s->size=size+4;
    s->width=width;
    s->blocks=(s->size+width-1)/width;
    s->cursor=0;
    memset(s->data,0,sizeof s->data);
    memcpy(s->data,p+35,size);
    unsigned end=width*s->blocks-4;
    uint32_t crc=checksum(s->data,end);
    for(unsigned i=0;i<4;i++) s->data[end+i]=crc>>(8*i);
    return 1;
}

/* 0x35c48 uses big-endian bit fields and swaps the wire bytes in each
 * halfword at the last boundary. The first five fields are always u16. */
static void frame(Router *r,unsigned id,uint8_t *p,unsigned n)
{
    p[1]=id>=0x120 ? 7 : 9; p[3]=5; p[4]=1; p[6]=id; p[7]=id>>8;
    p[8]=n-12; p[9]=(n-12)>>8;
    for(unsigned i=10;i<n;i+=2) {
        uint8_t b=p[i]; p[i]=p[i+1]; p[i+1]=b;
    }
    r->ccl->post(p,n);
}

static void simple_frame(Router *r,unsigned id)
{
    uint8_t m[12]={0,0,0,0,0,0,0,0,0,0,255,255};
    if(id==0x4d9) {
        m[1]=3; m[3]=5; m[4]=1; m[6]=0xd9; m[7]=4;
        r->ccl->post(m,sizeof m);
    } else frame(r,id,m,sizeof m);
}

static void put24(uint8_t *p,unsigned value)
{
    p[0]=value>>16; p[1]=value>>8; p[2]=value;
}

/* 0x361ac, 0x36308 and 0x364c0. */
static void voice_frame(Router *r,unsigned id)
{
    CclState *s=&r->ccl->state;
    uint8_t m[32]={0};
    unsigned n=id==0x100?32:22;
    if(id==0x109 && s->op!=1) {
        m[10]=48;
        put24(m+12,s->destination); put24(m+15,s->source);
        m[18]=0x60;
    } else {
        unsigned option=id==0x109 ? !!s->call_option : s->call_option==1;
        unsigned priority=s->kind==1 ? 0 : s->kind==2 ? (id!=0x109 && (s->priority&1)) : 1;
        m[10]=s->kind==1?3:0; m[11]=option?16:0;
        m[12]=((s->option&1)<<7)|(option<<6)|(priority<<3)|(s->parameter&3);
        put24(m+13,s->destination); put24(m+16,s->source);
        if(id==0x100 && option) {
            m[20]=r->ccl->field_a5&7; m[21]=16; m[22]=r->ccl->field_a4;
            unsigned value=RUN(0x9e464);
            value=ONE(0xaf154,value);
            value=ONE(0xaf170,value);
            m[23]=value>>24; put24(m+24,value); put24(m+27,s->destination);
        }
    }
    m[19]=s->slot;
    m[n-2]=m[n-1]=255;
    frame(r,id,m,n);
}

static void rx_frame(Router *r,unsigned action,unsigned mode,unsigned arg)
{
    CclState *s=&r->ccl->state;
    unsigned type=s->op==1 ? 1 : s->kind==1 && s->confirmed==1 ? 4 : 3;
    uint8_t m[18]={[10]=type,0,(action<<4)|mode,arg,s->slot,0,255,255};
    frame(r,0x108,m,sizeof m);
}

static void send_block(Router *r)
{
    CclState *s=&r->ccl->state;
    unsigned n=s->width;
    if(s->cursor+n>sizeof s->data || (n&1)) { r->ccl->invalid++; return; }
    uint8_t m[272]={[10]=(s->format<<4)|(s->confirmed&15),s->blocks,s->slot};
    memcpy(m+14,s->data+s->cursor,n);
    m[n+14]=m[n+15]=255;
    s->cursor+=n; s->blocks--;
    frame(r,0x105,m,n+16);
}

/* 0x35dc0 and 0x3cbc4. Responses exchange the two 24-bit addresses. */
static void send_control(Router *r,unsigned code)
{
    CclState *s=&r->ccl->state;
    uint8_t m[24]={[10]=128|code,[20]=s->slot,s->cfg46b<<4,255,255};
    int reverse=code==5 || code==29 || code==32 || code==36;
    put24(m+14,code==56?0xffffff:reverse?s->source:s->destination);
    put24(m+17,reverse?s->destination:s->source);
    switch(code) {
    case 4:
        if(s->op!=1) { m[11]=16; m[12]=64; }
        m[12]|=(s->option&1)<<7 | (s->priority&1)<<3 | (s->parameter&3);
        break;
    case 5:
        m[12]=(s->option&1)<<7 | (s->parameter&3); m[13]=s->reason?33:32;
        break;
    case 18: case 31: m[11]=16; break;
    case 29: m[11]=16; m[12]=157; break;
    case 32:
        if(s->op==4) { m[11]=10; m[13]=253; }
        else { m[11]=16; m[12]=167; }
        break;
    case 36:
        m[11]=16;
        if(s->response==1 && s->op==4) m[13]=255;
        if(s->op>=5 && s->op<=7 && s->response<=1)
            m[13]=(s->response<<7) | (s->op==5?127:s->op==6?126:0);
        break;
    case 38: m[12]=192|(s->flag34&63); m[13]=33; break;
    case 39: m[11]=16; m[12]=9; m[13]=r->ccl->field_54; break;
    case 61: {
        int data=s->op==2 || s->op==3;
        m[12]=(data<<7)|((s->kind!=1)<<6);
        m[13]=s->remaining+(data?s->blocks:0);
        break;
    }
    }
    frame(r,0x103,m,sizeof m);
}

/* 0x36650 / 0x3c370. Only response headers reverse the IDs. */
static void send_header(Router *r)
{
    CclState *s=&r->ccl->state;
    unsigned fmt=s->mode;
    uint8_t m[24]={[20]=s->slot,255,255,255};
    if(fmt<=3 || fmt==13 || fmt==14) {
        m[10]=((s->kind!=1 && fmt!=3)<<7)|((s->confirmed&1)<<6)|fmt;
        m[11]=s->sap<<4;
        put24(m+12,fmt==1?s->source:s->destination);
        put24(m+15,fmt==1?s->destination:s->source);
        if(fmt==1) {
            static const uint8_t status[]={8,64,72,80,96};
            m[19]=status[s->flag4cb<=4?s->flag4cb:0]|(s->sequence&7);
        } else if(fmt==2 || fmt==3) {
            m[11]|=(s->blocks*s->width-s->size)&15;
            m[18]=128|(s->blocks&127); m[19]=fmt==3?8:0;
        } else if(fmt==13 || fmt==14) {
            m[11]|=s->blocks&15;
            m[18]=fmt==13?((s->tag&63)<<2)|1:1;
        }
    } else if(fmt==15) {
        m[10]=(s->sap<<4)|15;
        m[12]=s->destination>>24; put24(m+13,s->destination);
        m[16]=s->source>>24; put24(m+17,s->source);
    }
    frame(r,0x102,m,sizeof m);
    s->active=1;
}

/* 0x37ed8 selects the first outgoing step. */
static void select_step(Router *r)
{
    CclState *s=&r->ccl->state;
    switch(s->op) {
    case 1:
        s->remaining=0;
        if(s->kind==1 && s->confirmed==1) s->step=0;
        else { s->headers=3; s->step=21; }
        break;
    case 2: case 3: s->remaining=24; s->step=4; break;
    case 4: case 5: case 6: case 7: case 13:
        if(s->kind!=1) { reset(r); return; }
        s->remaining=5; s->step=4; s->response=0; break;
    case 8: s->remaining=0; s->step=5; break;
    case 10:
        if(s->kind!=2) { reset(r); return; }
        s->remaining=3; s->step=4; break;
    case 11: s->remaining=5; s->step=4; break;
    default: s->step=255;
    }
}

/* 0x38020. State changes happen after the corresponding frame request. */
void ccl_advance(Router *r)
{
    CclState *s=&r->ccl->state;
    static const uint8_t after[14]={255,0,22,22,11,3,3,3,255,255,6,7,255,9};
    static const uint8_t frames[12]={[0]=4,[3]=36,[7]=29,[9]=31,[11]=18};
    s->active=1;
    if(s->step<12 && frames[s->step]) {
        send_control(r,frames[s->step]);
        s->phase=2;
        start(r,0,s->initial_period,&s->timer0);
    } else switch(s->step) {
    case 4:
        send_control(r,61);
        s->phase=2;
        if(!--s->remaining) s->step=s->op<14 ? after[s->op] : 255;
        return;
    case 5:
        send_control(r,56);
        if(s->remaining) { s->remaining--; return; }
        break;
    case 6: send_control(r,39); s->phase=2; break;
    case 20: voice_frame(r,0x100); s->phase=4; break;
    case 21:
        voice_frame(r,0x101); s->phase=2;
        s->step=--s->headers ? 21 : 20;
        return;
    case 22: send_header(r); s->phase=4; s->step=23; return;
    case 23:
        send_block(r);
        if(s->blocks) return;
        if(s->kind==1 && s->confirmed==1) { s->step=24; return; }
        break;
    case 24:
        voice_frame(r,0x109);
        start(r,14,r->ccl_period,&s->timer14);
        break;
    }
    s->step=255;
}

static void prepare(Router *r,const uint8_t *p,unsigned n,int retry)
{
    CclState *s=&r->ccl->state;
    if(!retry) {
        if(s->active==1) { post(r,0x4dd,0,8); return; }
        if((p[18]==2 || p[18]==3) && !packet_data(s,p,n)) { r->ccl->invalid++; return; }
        s->direction=2; s->destination=id24(p+10); s->source=id24(p+14);
        s->op=p[18]; s->kind=p[19]; s->option=p[20]; s->parameter=p[21];
        s->confirmed=p[22]; s->slot=p[23]; s->call_option=p[25]; s->priority=p[26];
    } else if(p[24]!=1) { post(r,0x4dd,0,9); return; }
    select_step(r);
    if(s->step==255) { post(r,0x4dd,0,10); return; }
    start(r,9,s->deadline,&s->timer9);
    ready(r,!retry);
    ccl_advance(r);
}

static void finish(Router *r)
{
    CclState *s=&r->ccl->state;
    s->active=0;
    TWO(PC_TIMER_CANCEL,14,r->ccl_thread);
    s->timer14=3;
    if(s->direction==2 && s->op!=1) {
        if((s->op==2 || s->op==3) && s->confirmed && !(s->size==37 && s->op==2)) {
            if(s->confirmed==1) {
                post(r,0x4e2,0,0);
                s->phase=3;
                start(r,1,s->ack_timeout+720,&s->timer_ack);
            }
            return;
        }
        post(r,0x4e2,0,0);
        post(r,0x4e0,1,255);
    } else if(s->direction==1 || s->direction==2) post(r,0x4e2,0,0);
    else return;
    reset(r);
}

static void stop_deadline(Router *r)
{
    CclState *s=&r->ccl->state;
    if(s->timer9==1) { TWO(PC_TIMER_CANCEL,9,r->ccl_thread); s->timer9=0; }
}

static void cancel(Router *r,unsigned reason)
{
    CclState *s=&r->ccl->state;
    if(s->closing==1) return;
    s->closing=1;
    if(!(reason&253) && (s->phase==2 || s->phase==4)) {
        if(s->direction==2) {
            if(s->op==1) {
                if(s->step>=1 && s->step<=19) { s->step=255; return; }
                stop_deadline(r);
                if(s->active==1) voice_frame(r,0x109);
                else goto idle;
            } else if(s->op!=10) { s->step=255; return; }
            else goto idle;
        } else if(s->direction==1) simple_frame(r,0x121);
        else return;
        start(r,14,r->ccl_period,&s->timer14);
        return;
    }
    if(s->phase==5 && s->op==1) {
        rx_frame(r,0,0,0);
        if(!(reason&253)) post(r,0x4df,0,255);
    }
    post(r,0x4e3,1,255);
    reset(r);
    return;
idle:
    reset(r);
    post(r,0x4e3,1,255);
}

static void retry(Router *r)
{
    CclState *s=&r->ccl->state;
    if(s->op==1) {
        if(!--s->attempts) { post(r,0x4df,255,4); reset(r); return; }
    } else if(s->op==10 || !--s->retries) {
        post(r,0x4e0,0,4); reset(r); return;
    }
    s->remaining=s->preambles;
    s->step=s->remaining ? 4 : s->op==1 ? 0 : (s->op==2 || s->op==3) ? 22 : 3;
    ready(r,0);
    ccl_advance(r);
}

/* 0x392d0, 0x395d0, 0x39d48. The same completion has different
 * acknowledgement semantics during setup, signalling and payload. */
static void completion(Router *r,unsigned fn,const uint8_t *p)
{
    CclState *s=&r->ccl->state;
    int payload=fn==0x39d48;
    if(!payload && s->closing==1) return;
    TWO(PC_TIMER_CANCEL,9,r->ccl_thread); s->timer9=3;
    if(p[10]==255) {
        post(r,payload ? 0x5fe : 0x4dd,payload ? 255 : 0,p[11]);
        reset(r); return;
    }
    if(fn==0x392d0) {
        if(s->op==8 && s->step!=255) {
            ccl_advance(r);
            start(r,9,s->deadline,&s->timer9);
        }
        return;
    }
    if(!payload && s->op==8) { reset(r); return; }
    if((payload || s->op!=10) && !s->flag4ba) {
        int ack=(s->op==1 || (!payload && s->op==3)) && s->kind==1 && s->confirmed==1;
        if(!payload && s->op>=4 && s->op<=7) ack=1;
        post(r,0x4dd,ack ? 1 : 2,255); s->flag4ba=1;
    }
    ccl_advance(r);
    if(s->step!=255) start(r,9,s->deadline,&s->timer9);
}

static uint32_t net24(const uint8_t *p)
{
    return (uint32_t)p[0]<<16 | p[1]<<8 | p[2];
}
static void put32(uint8_t *p,uint32_t v)
{
    for(unsigned i=0;i<4;i++) p[i]=v>>(8*i);
}
static void incoming(Router *r,unsigned color,int control)
{
    CclState *s=&r->ccl->state;
    uint8_t m[27]={0,3,0,5,1,0,control?0xdb:0xda,4,control?14:15,0};
    put32(m+10,s->destination); put32(m+14,s->source);
    m[18]=control==2?12:control?s->op:s->option;
    m[19]=control?s->option:s->op;
    m[20]=control?0:s->kind;
    m[21]=s->call_option; m[22]=s->received_slot;
    m[23]=control?255:s->priority;
    m[24]=control?255:color; m[25]=m[26]=255;
    r->ccl->post(m,control?26:27);
}

static void voice_header(Router *r,const uint8_t *p)
{
    CclState *s=&r->ccl->state;
    unsigned color=p[11]&15,code=p[18]&63;
    if(p[10] || p[11]>>4 || (!r->ccl->promiscuous && color!=s->cfg46b)) return;
    s->direction=2; s->op=1;
    s->call_option=p[19]==16 && (p[20]&64);
    s->option=p[20]>>7; s->parameter=p[20]&3;
    s->source=net24(p+24); s->destination=net24(p+21);
    s->received_slot=p[27]; s->priority=(p[20]>>3)&1;
    if(code==3) s->kind=1;
    if(!code) s->kind=s->destination>=0xfffff0 ? 3 : 2;
    incoming(r,color,0);
}

static void data_header(Router *r,const uint8_t *p,int waiting)
{
    CclState *s=&r->ccl->state;
    unsigned color=p[11]&15,fmt=p[18]&15,group=p[18]>>7;
    if(p[10] || p[11]>>4 || color!=s->cfg46b) return;
    int interrupted=waiting && s->op==1;
    if(interrupted) { post(r,0x4df,0,255); reset(r); }
    else if(waiting) {
        if(s->op!=2 && s->op!=3) return;
        TWO(PC_TIMER_CANCEL,1,r->ccl_thread);
        if(group) return;
        if(fmt==1) {
            int ok=(p[27]>>3)==1;
            post(r,0x4e0,ok,ok?255:5); reset(r); return;
        }
        if(fmt!=3 || s->op!=2 || (p[27]&128)) return;
        s->pending=1; s->phase=1;
    } else {
        if(fmt==1) return;
        s->direction=2;
    }
    if(!interrupted) s->received_slot=p[28];
    s->confirmed=(p[18]>>6)&1; s->mode=fmt; s->sap=p[19]>>4;
    s->destination=net24(p+20); s->source=net24(p+23);
    s->kind=group ? (!interrupted && s->destination>=0xfffff0 ? 3 : 2) : 1;
    s->op=fmt==2 || fmt==3 ? 2 : 3;
    if(fmt==2 || fmt==3) s->expected_blocks=p[26]&127;
    if(fmt==3 && !interrupted) s->sequence=(p[27]>>4)&7;
    if(fmt==13 || fmt==14) s->expected_blocks=p[19]&15;
    s->width=s->offset=s->size=0;
    incoming(r,color,0);
}

static void end_header(Router *r,const uint8_t *p)
{
    CclState *s=&r->ccl->state;
    if(p[10]) return;
    if((p[18]&63)==3 || !(p[18]&63)) {
        s->direction=2; s->destination=net24(p+21); s->source=net24(p+24);
        uint8_t m[22]={0,3,0,5,1,0,0xe6,4,10,0,p[11]&15,p[27]};
        put32(m+12,s->destination); put32(m+16,s->source); m[20]=m[21]=255;
        r->ccl->post(m,sizeof m);
    }
    if(s->phase!=3) reset(r);
}

/* 0x36d8c, thresholds in ROM at 0xd2396. */
static unsigned fragments(unsigned encoding,unsigned length)
{
    static const uint8_t capacity[3][4]={{7,6,6,3},{15,13,13,6},{23,20,20,10}};
    for(unsigned i=0;i<3;i++) if(length<=capacity[i][encoding]) return i+1;
    return 4;
}

static unsigned bits(const uint8_t *p,unsigned pos,unsigned width)
{
    unsigned value=0;
    for(unsigned i=pos;i<pos+width;i++) value=value*2+((p[i/8]>>(7-i%8))&1);
    return value;
}

static void embedded(Router *r,const uint8_t *p)
{
    Ccl *c=r->ccl;
    uint8_t *w=c->state.work;
    unsigned code=p[18]&63;
    if(code==8) {
        w[0]=1; w[4]=(p[20]>>1)&7;
        put32(w+8,bits(p,167,25)); put32(w+12,net24(p+24));
    } else if(code==4) {
        w[0]=2; w[4]=p[20]>>6; w[5]=(p[20]>>1)&31;
        c->part=0; c->parts=fragments(w[4],w[5]);
        unsigned width=w[4]?8:7;
        for(unsigned i=0;i<(w[4]?6u:7u);i++) w[6+i]=bits(p,160+(i+1)*width,width);
        if(c->parts!=1) return;
    } else {
        if(w[0]!=2) return;
        unsigned width=w[4]?8:7, count=w[4]?7:8;
        unsigned start=5+count*(1u+c->part);
        if(start+count>sizeof c->state.work) { c->invalid++; return; }
        for(unsigned i=0;i<count;i++) w[start+i]=bits(p,160+i*width,width);
        if(++c->part+1!=c->parts) return;
    }
    uint8_t m[52]={0,3,0,5,1,0,0xeb,4,40};
    m[10]=w[0]; m[12]=w[4];
    if(w[0]==1) memcpy(m+16,w+8,8);
    else memcpy(m+13,w+5,32);
    m[48]=m[49]=255;
    c->post(m,sizeof m);
}

static void voice_update(Router *r,const uint8_t *p,int partial)
{
    CclState *s=&r->ccl->state;
    unsigned code=p[18]&63;
    int mismatch=0;
    if(!p[10] && !(p[11]>>4)) {
        if(partial && code!=0 && code!=3) embedded(r,p);
        else mismatch=(!r->ccl->promiscuous && (p[11]&15)!=s->cfg46b) ||
            p[27]!=s->received_slot || (p[19]==16 && (p[20]&64))!=s->call_option ||
            p[20]>>7!=s->option || net24(p+21)!=s->destination ||
            (!partial && net24(p+24)!=s->source);
    }
    if(partial) {
        if(!mismatch) s->mismatches=0;
        else if(++s->mismatches>3) return;
    } else if(mismatch) { ccl_control(r,0x3a198,NULL,0); return; }
    TWO(PC_TIMER_CANCEL,2,0);
    start(r,2,s->wait_period,&s->timer2);
}

static int valid_crc(const CclState *s)
{
    if(s->offset<4 || s->offset>sizeof s->data || s->offset%2) return 0;
    unsigned n=s->offset-4;
    return checksum(s->data,n)==(half(s->data+n) | (uint32_t)half(s->data+n+2)<<16);
}

static void deliver_data(Router *r)
{
    CclState *s=&r->ccl->state;
    unsigned n=s->offset;
    /* Stock leaves bytes 10 and 11 untouched. Never expose stale pool data. */
    uint8_t m[1056]={0,3,0,5,1,0,0xdc,4,n+20,(n+20)>>8};
    put32(m+12,s->destination); put32(m+16,s->source);
    m[20]=s->op; m[21]=s->kind; m[25]=s->slot; m[26]=21; m[27]=1;
    m[28]=n; m[29]=n>>8;
    memcpy(m+30,s->data,n);
    m[30+n]=m[31+n]=255;
    r->ccl->post(m,n+32);
}

/* 0x3a61c. Unconfirmed data ends on the last block. */
static void receive_block(Router *r,const uint8_t *p,unsigned n)
{
    CclState *s=&r->ccl->state;
    if(s->op!=2 && s->op!=3) return;
    TWO(PC_TIMER_CANCEL,2,r->ccl_thread); s->timer2=3;
    if(!p[10] && (p[11]&15)==s->cfg46b && p[19]>>4!=9) {
        unsigned width=p[8]*256u+p[9]-10;
        if(width>255 || width>n-20 || width+s->offset>sizeof s->data) {
            r->ccl->invalid++;
        } else {
            s->width=width;
            memcpy(s->data+s->offset,p+20,width);
            s->size+=width; s->offset+=width;
            if(s->expected_blocks*width==s->offset && !s->confirmed) {
                if(valid_crc(s)) s->crc_ok=1;
                if(s->crc_ok==1) deliver_data(r);
                else post(r,0x4e0,0,7);
                reset(r); rx_frame(r,0,0,0);
                return;
            }
        }
    }
    start(r,2,120,&s->timer2);
}

/* 0x3a898. Confirmed data waits for the matching slot terminator. */
static void terminate(Router *r,const uint8_t *p)
{
    CclState *s=&r->ccl->state;
    if(p[10] || p[27]!=s->slot) return;
    TWO(PC_TIMER_CANCEL,2,r->ccl_thread); s->timer2=3;
    if(s->op==1) { post(r,0x4de,1,0); rx_frame(r,0,0,0); }
    else if((s->op==2 || s->op==3) && s->confirmed==1) {
        s->confirmed=0; s->mode=1;
        if(s->expected_blocks*s->width==s->offset && valid_crc(s)) {
            s->flag4cb=0; deliver_data(r);
        } else { s->flag4cb=255; post(r,0x4e0,0,7); }
        if(s->data[30]==191 && s->op==2) {
            ready(r,0); s->mode=1; send_header(r);
        }
    }
    reset(r);
}

/* 0x38c54 / 0x3de9c, two 20-bit values with separate flag fields. */
static void save_extended(Router *r,const uint8_t *p)
{
    CclState *s=&r->ccl->state;
    uint8_t *v=s->saved;
    unsigned first=p[20]*8+(p[21]>>5);
    v[0]=first; v[1]=first>>8; v[2]=p[21]&31;
    v[3]=(p[24]>>1)&3; v[4]=(p[27]>>1)&3;
    v[5]=(p[24]&1)*2+(p[27]&1); v[6]=p[23]&1;
    v[7]=0; /* unused padding in the ARM stack record */
    for(unsigned i=0;i<2;i++) {
        const uint8_t *a=p+22+i*3;
        put32(v+8+4*i,(a[0]<<12)|((a[1]>>1)<<5)|(a[2]>>3));
    }
    memcpy(r->saved,v,16);
    if(s->timer1==1) TWO(PC_TIMER_CANCEL,15,0);
    start(r,15,100,&s->timer1);
}

static void control_reply(Router *r,unsigned code,unsigned value,uint32_t dst,uint32_t src)
{
    CclState *s=&r->ccl->state;
    if(code==38) {
        if(dst!=s->destination || src!=s->source) return;
    } else if(code!=32 || s->op!=10) {
        if(dst!=s->source || src!=s->destination) return;
        if(code==36 && (!value || value==126 || value==127)) return;
    }
    TWO(PC_TIMER_CANCEL,0,0); s->timer0=3;
    int ok;
    switch(code) {
    case 5:
        if(s->op==1) {
            s->headers=s->cfg4c2; s->step=s->headers ? 21 : 20;
            post(r,0x4dd,2,255); ready(r,0); ccl_advance(r);
        }
        return;
    case 32:
        if(s->op!=4 && s->op!=10 && s->op!=13) { reset(r); return; }
        ok=1; break;
    case 36:
        ok=(s->op==5 && value==255) || (s->op==6 && value==254) || (s->op==7 && value==128);
        break;
    case 29: ok=1; break;
    case 38: ok=0; break;
    default: return;
    }
    post(r,0x4e0,ok,ok?255:9);
    reset(r);
}

static void control_block(Router *r,unsigned fn,const uint8_t *p)
{
    CclState *s=&r->ccl->state;
    unsigned code=p[18]&63,color=p[11]&15;
    if(p[10]) {
        if(fn!=0x39728 && s->timer1==1) start(r,15,100,&s->timer1);
        return;
    }
    if(s->extended==4 && color==15 && code==7) {
        s->received_slot=p[28]; s->flag34=code; save_extended(r,p);
        return;
    }
    if(color!=s->cfg46b || (fn==0x38f2c && s->op!=2)) return;
    uint32_t dst=net24(p+22),src=net24(p+25);
    if(fn==0x39728) { control_reply(r,code,p[21],dst,src); return; }
    s->direction=2; s->received_slot=p[28]; s->flag34=code;
    s->destination=dst; s->source=src;
    if(fn==0x38f2c) {
        if(code==61) incoming(r,color,2);
        return;
    }
    switch(code) {
    case 4:
        s->call_option=p[19]==16 && (p[20]&64);
        s->op=s->kind=1; s->option=p[20]>>7; s->parameter=p[20]&3;
        break;
    case 31: s->op=13; break;
    case 18: s->op=4; break;
    case 61: s->op=12; break;
    case 29: s->destination=src; s->source=dst; s->op=11; break;
    case 36:
        s->destination=src; s->source=dst;
        if(p[21]==127) s->op=5;
        else if(p[21]==126) s->op=6;
        else if(!p[21]) s->op=7;
        else { reset(r); return; }
        break;
    case 32: case 39: {
        if(code==39) { s->op=10; s->option=1; }
        uint8_t m[24]={0,3,0,5,1,0,code==32?0xe4:0xe5,4,12};
        put32(m+12,dst); put32(m+16,src);
        m[20]=s->received_slot; m[22]=m[23]=255;
        r->ccl->post(m,sizeof m);
        return;
    }
    default: return;
    }
    incoming(r,color,1);
}

/* The encoder writes MSB-first, then exchanges bytes within each bus word. */
static void append(uint8_t *p,unsigned *pos,unsigned value,unsigned width)
{
    while(width) {
        unsigned i=(*pos)++;
        p[i/8]^=((value>>--width)&1)<<(7-i%8);
    }
}

static void send_embedded(Router *r,const uint8_t *p)
{
    if(p[10]!=1 && p[10]!=2) return;
    uint8_t m[54]={9,0,5,0,0,1,1,11,0,41,0,1};
    unsigned pos=96;
    if(p[10]==1) {
        append(m,&pos,8,8); pos+=12;
        append(m,&pos,p[12],3);
        append(m,&pos,id24(p+16)|((uint32_t)p[19]<<24),25);
        append(m,&pos,id24(p+20),24);
    } else {
        static const uint8_t limit[4]={31,27,27,13};
        unsigned encoding=p[12];
        if(encoding>3) { r->ccl->invalid++; return; }
        unsigned length=p[13]<limit[encoding]?p[13]:limit[encoding];
        m[11]=fragments(encoding,length);
        unsigned width=encoding?8:7;
        unsigned next=14;
        for(unsigned part=0;part<4;part++) {
            append(m,&pos,4+part,8); pos+=8;
            unsigned count=encoding?7:8;
            if(!part) {
                append(m,&pos,encoding,2); append(m,&pos,length,5);
                if(encoding) pos++;
                count--;
            }
            while(count--) append(m,&pos,p[next++],width);
            pos+=8;
        }
    }
    for(unsigned i=0;i<54;i+=2) {
        uint8_t b=m[i]; m[i]=m[i+1]; m[i+1]=b;
    }
    r->ccl->post(m,53);
}

static void dispatch(Router *r,unsigned fn,const uint8_t *p,unsigned n)
{
    CclState *s=&r->ccl->state;
    switch(fn) {
    case 0x36df0: send_embedded(r,p); break;
    case 0x38cc0: case 0x38f2c: case 0x39728: control_block(r,fn,p); break;
    case 0x3a1e0: case 0x3a32c: voice_update(r,p,fn==0x3a32c); break;
    case 0x3a61c: receive_block(r,p,n); break;
    case 0x3a898: terminate(r,p); break;
    case 0x3768c: {
        uint8_t m[32]={0,3,0,5,1,0,0xe8,4,20,0,s->received_slot,15};
        memcpy(m+14,r->saved,16);
        r->ccl->post(m,sizeof m);
        break;
    }
    case 0x392d0: case 0x395d0: case 0x39d48: completion(r,fn,p); break;
    case 0x3aa34: post(r,0x4df,0,255); reset(r); break;
    case 0x39724: break;
    case 0x38924: voice_header(r,p); break;
    case 0x38a78: case 0x39a70: data_header(r,p,fn==0x39a70); break;
    case 0x390f8: end_header(r,p); break;
    case 0x39074:
        if(p[19]>>4==9) {
            uint8_t m[32]={0,3,0,5,1,0,0xdc,4,20,0,p[10],p[11]&15,0,0,0,0,
                           255,255,255,0,9,0,0,0,0,p[18],21,1,0,0,255,255};
            r->ccl->post(m,sizeof m);
        }
        break;
    case 0x3a800:
        if((p[11]&15)==s->cfg46b) {
            TWO(PC_TIMER_CANCEL,2,r->ccl_thread);
            start(r,2,s->wait_period,&s->timer2);
        }
        break;
    case 0x3b40c:
        reset(r);
        s->initial_period=half(p+10); s->ack_timeout=half(p+12);
        s->cfg3e=p[14]; s->cfg4c2=p[15]; s->cfg4c3=p[16]; s->preambles=p[17]; s->cfg30=p[18];
        s->deadline=300; s->wait_period=400; r->ccl_period=s->release_period=500;
        post(r,0x5fb,1,255);
        break;
    case 0x3b554:
        s->cfg472=p[10]; s->cfg4bb=p[11]; s->cfg4ad=p[12]; s->extended=p[13];
        s->cfg4b0=p[15]; s->cfg46b=p[16]; s->wait_period=1000;
        post(r,0x5fd,1,255);
        break;
    case 0x3b30c: s->cfg4c3=s->preambles=p[11]; break;
    case 0x3b32c:
        if(s->direction==1 && s->op==1 && s->phase==5) { post(r,0x4df,0,255); reset(r); }
        break;
    case 0x3b64c: cancel(r,p[10]); break;
    case 0x3a130: case 0x39498: case 0x38308:
        if(fn==0x3a130) post(r,0x4df,0,255);
        if(fn!=0x38308) reset(r);
        if(s->active==1) { post(r,0x4dd,0,8); break; }
        s->direction=s->op=1;
        ready(r,1);
        simple_frame(r,0x120);
        post(r,0x4dd,2,255);
        s->phase=4;
        break;
    case 0x38384: prepare(r,p,n,0); break;
    case 0x394b0:
        if(p[18]==s->op) prepare(r,p,n,1);
        else { reset(r); prepare(r,p,n,0); }
        break;
    case 0x3a154:
        if(s->active==1) post(r,0x4dd,0,255);
        post(r,0x4dd,0,9);
        break;
    case 0x386b8: {
        s->reason=p[10]; s->slot=p[11]; s->op=p[12];
        ready(r,40);
        unsigned frame;
        switch(s->op) {
        case 1: frame=5; break;
        case 4: case 13: frame=s->reason==1 ? 32 : 38; break;
        case 5: case 6: case 7:
            if(s->reason==1) s->response=1;
            frame=s->reason==1 ? 36 : 38;
            break;
        case 10: frame=32; break;
        case 11: frame=29; break;
        default: return;
        }
        send_control(r,frame);
        reset(r);
        break;
    }
    case 0x39194:
        if(s->active==1) { post(r,0x4dd,0,8); break; }
        ready(r,30);
        s->direction=2; s->destination=id24(p+10); s->source=id24(p+14);
        s->op=p[18]; s->kind=p[19]; s->option=p[20]; s->parameter=p[21];
        s->confirmed=p[22]; s->slot=p[23]; s->flag4cb=p[24]; s->mode=1;
        if(s->op==2 || s->op==3) s->sap=s->op==2 ? 4 : 10;
        send_header(r);
        break;
    case 0x3879c:
        s->slot=p[10]; memcpy(s->saved,p+14,16);
        memcpy(r->saved,s->saved,16);
        s->step=8; s->remaining=p[13]; s->flag4ba=1; s->direction=2;
        ready(r,0); ccl_advance(r);
        start(r,9,s->deadline,&s->timer9);
        break;
    case 0x38844:
        if(!(p[10]>>4)) {
            s->slot=p[12]; rx_frame(r,0,p[10]&15,0); reset(r);
        } else {
            if(s->direction==2) {
                s->slot=p[12]; rx_frame(r,1,p[10]&15,p[11]);
                start(r,2,s->wait_period,&s->timer2);
            }
            s->phase=5;
        }
        break;
    case 0x388e8: simple_frame(r,0x4d9); s->direction=s->op=1; break;
    case 0x38910: case 0x3a190: case 0x3a194: reset(r); break;
    case 0x38914: if(half(p+12)==1) reset(r); break;
    case 0x390b4:
        if(s->pending==1) { s->pending=0; s->op=2; post(r,0x4e0,1,255); }
        reset(r); post(r,0x4e2,0,0);
        break;
    case 0x3939c: retry(r); break;
    case 0x39558:
        if(s->kind==1 && s->confirmed==1) {
            if(s->active) { s->step=255; s->abort_pending=1; return; }
            post(r,0x4df,0,255);
        } else voice_frame(r,0x109);
        reset(r);
        break;
    case 0x399bc:
        s->closing=0;
        post(r,0x4e2,0,0);
        if(s->step!=255) { post(r,0x4df,255,6); reset(r); break; }
        if(s->op==10) reset(r);
        if(s->abort_pending==1) { post(r,0x4df,0,255); s->abort_pending=0; reset(r); }
        s->active=0;
        break;
    case 0x39a58: post(r,0x4e0,0,5); reset(r); break;
    case 0x39e54:
        if(s->direction==2) {
            if(!s->closing) { voice_frame(r,0x109); s->closing=1; }
            else if(s->closing==1) reset(r);
        } else if(s->direction==1) simple_frame(r,0x121);
        start(r,14,r->ccl_period+(s->extended==1 ? 90 : 0),&s->timer14);
        break;
    case 0x39fdc: case 0x39f18:
        if(!half(p+12)) break;
        if(s->op==1) {
            if(s->step>=1 && s->step<=19) { s->step=255; break; }
            stop_deadline(r); voice_frame(r,0x109); start(r,14,r->ccl_period,&s->timer14);
        } else if(s->op==10) { reset(r); post(r,0x4e3,1,255); }
        break;
    case 0x39fe0: finish(r); break;
    case 0x3a0e8: case 0x3a198:
        if(s->op==1) { post(r,0x4de,0,0); rx_frame(r,0,0,0); }
        else post(r,0x4e0,0,7);
        reset(r);
        break;
    case 0x37eac:
        if(s->step!=255) { post(r,0x5fe,255,6); reset(r); }
        break;
    case 0x38020: ccl_advance(r); break;
    }
}

int ccl_control(Router *r,unsigned fn,const uint8_t *p,unsigned n)
{
    if(!r->ccl || !r->ccl->post) return 0;
    unsigned need=0;
    switch(fn) {
    case 0x392d0: case 0x395d0: case 0x39d48: need=12; break;
    case 0x3768c: case 0x3aa34: case 0x39724: break;
    case 0x3a1e0: case 0x3a32c: case 0x3a898: case 0x38924: case 0x390f8: need=30; break;
    case 0x38a78: case 0x39a70: need=31; break;
    case 0x3a61c: case 0x39074: need=20; break;
    case 0x38cc0: case 0x38f2c: case 0x39728: case 0x3a800: need=32; break;
    case 0x36df0: need=45; break;
    case 0x3b40c: need=19; break;
    case 0x3b554: need=17; break;
    case 0x3b30c: need=12; break;
    case 0x3b64c: need=11; break;
    case 0x38384: case 0x394b0: need=27; break;
    case 0x386b8: case 0x38844: need=13; break;
    case 0x39194: need=25; break;
    case 0x3879c: need=30; break;
    case 0x38914: case 0x39fdc: case 0x39f18: need=14; break;
    case 0x3b32c: case 0x3a130: case 0x39498: case 0x38308: case 0x3a154:
    case 0x388e8: case 0x38910: case 0x3a190: case 0x3a194: case 0x390b4:
    case 0x3939c: case 0x39558: case 0x399bc: case 0x39a58: case 0x39e54:
    case 0x39fe0: case 0x3a0e8: case 0x3a198: case 0x37eac: case 0x38020: break;
    default: return 0;
    }
    CclState *s=&r->ccl->state;
    if(need && (!p || n<need)) { r->ccl->invalid++; return 1; }
    s->phase=r->phase;
    s->release_period=r->ccl_period;
    uint8_t *flags[]={&s->timer9,&s->timer1,&s->timer0,&s->timer_ack,&s->timer14,&s->timer2};
    for(unsigned i=0;i<6;i++) *flags[i]=r->ccl_timer[i];
    dispatch(r,fn,p,n);
    r->phase=s->phase;
    for(unsigned i=0;i<6;i++) r->ccl_timer[i]=*flags[i];
    return 1;
}

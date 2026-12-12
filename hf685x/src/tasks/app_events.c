#include "frame_format.h"
#include "service_pc.h"
#include "app_events.h"
#include <string.h>

#define RUN(fn) s->service(fn,0,0,0,0)
#define ONE(fn,a) s->service(fn,a,0,0,0)
#define TWO(fn,a,b) s->service(fn,a,b,0,0)

static unsigned word(const uint8_t *p)
{
    return p[0]+256u*p[1];
}
static uint32_t number(const uint8_t *p)
{
    return word(p)|((uint32_t)word(p+2)<<16);
}
static void put(uint8_t *p,unsigned v)
{
    p[0]=v; p[1]=v>>8;
}
static void put_number(uint8_t *p,uint32_t v)
{
    put(p,v); put(p+2,v>>16);
}

/* APP -> SP. 0x1132 reserves two bytes after the option. */
static void send(Application *s,unsigned id,unsigned value)
{
    unsigned type=id<0x1100?1:2;
    unsigned len=id==MSG_ANALOG_CALL || id==MSG_RELEASE_CALL || id==0x1123?0:id==0x1132?4:2;
    uint8_t p[16]={0,3,0,4,type,0,id,id>>8,len};
    put(p+10,value); put(p+10+len,65535);
    s->post(p,len+12);
}

static void report_busy(Application *s)
{
    uint8_t p[23]={0,4,0,3,1,0,0x16,16,11,0,1,0,0,0,255,255,0,0,0,0,0,255,255};
    s->post(p,sizeof p);
}

static void wake(Application *s)
{
    ONE(0x976a0,0x438370);
    if(!s->awake) s->awake=1;
    if(s->config[117]==2) TWO(0x976d8,0x438370,1000u*s->config[118]);
}

static int update_level(Application *s,unsigned value)
{
    unsigned level=value<=15?0:value<=20?1:value<=50?2:value<=70?3:4;
    if(level==s->state[8]) return 0;
    s->state[8]=level;
    return 1;
}

static unsigned channel(const Application *s);

static void volume(Application *s,unsigned advance)
{
    int value=(int8_t)s->state[9];
    unsigned up=advance && s->up;
    if(up) { value=(int8_t)(value+1); if(value>15) value=15; }
    else value=value>0?value-1:0;
    if(!value) s->up=1;
    if(value>14) s->up=0;
    s->global[15]=s->state[9]=value;
    TWO(PC_AUDIO_RX_PRESET,(unsigned)value,up);
    s->service(0x841cc,502,26,0x42dae6,1);
    if(value>0) send(s,0x1118,65+value);
}

static void shortcut(Application *s,unsigned key)
{
    if(s->secondary) return;
    if(key==0xfa02 || key==0xfc05) { volume(s,1); return; }
    unsigned offset=key==0xfa03 || key==0xfc06?154:key==0xfa04?156:
        key==0xfc03 || key==0xfc07?155:key==0xfc04?157:153;
    switch(s->config[offset]) {
    case 2: volume(s,1); break;
    case 3: volume(s,0); break;
    case 4: RUN(0x8641c); break;
    case 6: RUN(0x864d8); break;
    case 8: RUN(0x87af0); break;
    case 9: ONE(0x87bd4,0); break;
    case 10: RUN(0x86548); break;
    case 13: RUN(0x86b8c); break;
    case 14: TWO(0x8662c,2,channel(s)); break;
    case 20: case 21: ONE(0x8523c,1); break;
    case 22: RUN(0x864a0); break;
    case 25: RUN(0x862f8); break;
    case 37: RUN(0x85310); break;
    }
}

static int request_call(Application *s)
{
    uint8_t *m=s->call;
    memcpy(s->previous,m,20);
    if(m[15]==2) { send(s,MSG_ANALOG_CALL,0); return 1; }
    unsigned type=m[16];
    if(type && type<=3 && !(s->config[90]&(1u<<(type-1)))) return 0;
    uint8_t out[28]={0,3,0,4,1,0,1,16,16};
    memcpy(out+10,m,8);
    out[18]=1; out[19]=type; out[20]=m[11]; out[22]=m[10]; out[23]=m[13];
    out[24]=out[25]=255;
    s->post(out,sizeof out);
    return 1;
}

static int default_call(Application *s,int send)
{
    unsigned index=channel(s),mode=TWO(0x72c90,index,1),contact=0;
    if(mode==1) {
        contact=TWO(0x72c90,index,17)&255;
        if(!contact || contact>200) return 0;
    }
    mode=TWO(0x72c90,index,1)&255;
    if(mode!=2 && !contact) return 0;
    uint8_t *m=s->call;
    m[14]=1; m[15]=mode; m[11]=0;
    if(send) m[8]=3;
    if(mode!=2) {
        const uint8_t *c=s->config+1664+22*(contact-1);
        memcpy(m,c+18,4); memcpy(m+4,s->config+82,4);
        m[16]=c[1]; m[10]=s->state[20]; m[13]=0;
    }
    return send?request_call(s):1;
}

static void clear_notice(Application *s)
{
    if(s->notify==1) { send(s,0x1008,13<<8); s->notify=0; }
}

static void press(Application *s)
{
    uint8_t *q=s->state,*m=s->call;
    if(s->secondary || !TWO(0x72c90,channel(s),1)) return;
    if(q[16]==1) { send(s,0x1008,1<<8); q[16]=0; }
    if(!RUN(0x87a5c)) return;
    if(s->scanning==1) {
        s->scanning=0;
        if(m[8]) send(s,MSG_RELEASE_CALL,0);
        TWO(0x8532c,0,5); return;
    }
    if(number(q)==15) return;
    s->secondary=1;
    if(q[13]) {
        if(!q[14]) { RUN(0x865cc); return; }
        q[13]=2;
    }
    if(TWO(0x72c90,channel(s),14)==1) {
        send(s,0x1118,26); clear_notice(s); return;
    }
    default_call(s,0);
    if(m[8]==5 && m[13]==1) {
        send(s,0x1118,9); report_busy(s); clear_notice(s); return;
    }
    if(q[14]) ONE(0x87bd4,3);
    if(m[8]==9 || m[8]==5 || m[8]==6 || (m[8]==4 && number(q)==1)) {
        if(request_call(s)) m[8]=3;
    } else if(q[14]) {
        RUN(0x87c00); q[14]=4; m[8]=3;
    } else if(s->notify==1) {
        s->notify=0; m[15]=1; m[16]=1; m[11]=m[13]=0;
        put_number(m,s->notice_id); memcpy(m+4,s->config+82,4);
        m[10]=q[20];
        if(request_call(s)) m[8]=3;
    } else if(default_call(s,1)) m[8]=3;
}

static void release(Application *s)
{
    uint8_t *q=s->state,*m=s->call;
    if(s->scanning==1 || !s->secondary || number(q)==15) return;
    s->secondary=0;
    if(!TWO(0x72c90,channel(s),1)) return;
    if(q[16]==1) { send(s,0x1008,1<<8); q[16]=0; }
    send(s,0x1118,0); send(s,MSG_RELEASE_CALL,0);
    if(m[8]==3) m[8]=(m[9]==9 || (m[9]>=4 && m[9]<=6))?m[9]:0;
    if(q[14]==4 || q[14]==5) q[14]=6;
    if(q[13]==3) { q[13]=1; send(s,MSG_SCAN_REQUEST,0x201); }
}

static void transition(Application *s,unsigned op,unsigned arg,unsigned reason)
{
    uint8_t *q=s->state,*m=s->call;
    switch(op) {
    case 4:
        if(arg) {
            if(q[14]==6) q[14]=4;
            if(arg!=1) { memcpy(m,s->previous,20); memset(s->previous,0,20); }
            m[9]=4;
        } else s->scanning=0;
        m[8]=4; put(q+10,7); break;
    case 7:
        if(m[8]) m[8]=m[9]=9;
        break;
    case 8:
        if(!m[8]) break;
        if(s->secondary) { if(reason==17) m[8]=m[9]=0; }
        else if(!s->scanning) m[8]=m[9]=9;
        break;
    case 10:
        if((m[8]==3 || m[8]==4) && (reason==4 || reason==13 || reason==17) && s->scanning==1) {
            TWO(0x8532c,0,5); s->scanning=0;
        }
        memset(m,0,20); put(q+10,1); break;
    }
}

static void key(Application *s,unsigned code)
{
    if(s->locked) {
        if(code==0xfc09) { s->locked=0; ONE(PC_IND_OUTPUT1_ALIAS2,0); }
        return;
    }
    if(!s->enabled) return;
    wake(s);
    if(code==0xfa00 || code==0xfa01 || code==0xfb00 || code==0xfb01)
        (code<0xfb00?press:release)(s);
    else if((code>=0xfa02 && code<=0xfa04) || (code>=0xfc02 && code<=0xfc08))
        shortcut(s,code);
    else if(code==0xfc09) {
        send(s,0x1118,3);
        s->global[15]=s->state[9];
        s->service(0x841cc,502,26,0x42dae6,1);
        s->service(0x841cc,504,100,0x425950,1);
        ONE(0xa83b0,1);
        if(RUN(0x95284)) RUN(0x48694);
    }
}

static unsigned channel(const Application *s)
{
    return word(s->state+6);
}

static void refresh(Application *s)
{
    s->state[20]=(uint8_t)(TWO(0x72c90,channel(s),37)-1)<=29;
}

static void select_channel(Application *s,unsigned zone,unsigned position,unsigned index)
{
    s->state[4]=zone; s->state[5]=position;
    put(s->state+6,index);
    refresh(s);
}

static unsigned scan_list(Application *s)
{
    unsigned n=TWO(0x72c90,s->state[13]?s->saved_channel:channel(s),35)&255;
    return n<=32?n:0;
}

static void initialize(Application *s)
{
    uint8_t *q=s->state;
    update_level(s,100);
    put(q+10,1); q[9]=s->global[15];
    q[4]=s->global[3]; q[5]=s->global[4];
    put(q+6,TWO(0x85d1c,q[5],q[4]));
    refresh(s);
    put_number(q+22,s->config[114]*1000u);
    put_number(q+26,s->config[115]*1000u);
    s->enabled=1;
    wake(s);
    ONE(0x866b8,(scan_list(s)-1)&255);
    refresh(s);
    ONE(0x87db0,channel(s));
    if(s->global[9]==1) send(s,0x1132,1);
}

static void scan_result(Application *s,const uint8_t *p)
{
    if(!s->secondary && !s->scanning) return;
    uint8_t *q=s->state,*m=s->call;
    if(word(p+14)!=channel(s)) {
        select_channel(s,p[10],p[12],word(p+14));
        memset(m,0,20);
    }
    scan_list(s);
    if(m[8]==5 && (m[16]==3 || m[13]==1)) {
        send(s,0x1118,9);
        if(s->notify==1) { send(s,0x1008,13<<8); s->notify=0; }
        return;
    }
    if(number(q)==15) return;
    if(TWO(0x72c90,channel(s),14)==1) { q[13]=3; return; }
    unsigned result;
    if(m[8]==9 || m[8]==5 || m[8]==6) result=request_call(s);
    else if(!q[14]) result=default_call(s,1);
    else { RUN(0x87c00); q[14]=4; result=1; }
    if((result&255)==1) { q[13]=2; m[8]=3; }
    else q[13]=3;
}

static void incoming(Application *s,const uint8_t *p)
{
    uint8_t *q=s->state,*m=s->call;
    wake(s);
    if(q[13]==1) q[13]=2;
    if(q[14]) ONE(0x87bd4,4);
    else if(p[18]==1) { q[14]=2; s->source=number(p+10); }
    if(p[19]!=1) return;
    memset(m,0,20);
    memcpy(m,p+(p[20]==1?14:10),4);
    memcpy(m+4,s->config+82,4);
    m[15]=1; m[16]=p[20]; m[11]=p[18]; m[10]=q[20]; m[13]=p[22];
    m[8]=5; put(q+10,6);
}

/* APP dispatcher 0x8598c. The queue owns the incoming buffer. */
int application_event(Application *s,unsigned id,const uint8_t *p,unsigned n)
{
    if(!s || !s->service || !s->post || !s->config || !s->global || !p || n<10 || word(p+6)!=id) return 0;
    uint8_t *q=s->state,*m=s->call;
    switch(id) {
    case 0xe24: if(n<12) return 0; key(s,word(p+10)); break;
    case 0xe27: case 0x1108: case 0x1109: break;
    case 0x1010:
        wake(s); q[14]=0;
        if(q[13]==1) q[13]=2;
        m[8]=m[9]=6; m[15]=2; put(q+10,6);
        break;
    case 0x1011: if(n<23) return 0; incoming(s,p); break;
    case 0x1013: case 0x1018:
        if(n<12) return 0;
        wake(s); transition(s,id==0x1013?7:8,p[10],p[11]); break;
    case 0x1014:
        if(n<20) return 0;
        wake(s); transition(s,10,p[16],p[19]); break;
    case 0x1016:
        if(n<13) return 0;
        if(p[10] || number(q)!=15) put_number(q,p[10]?p[12]:0);
        if(p[12]>=1 && p[12]<=3) transition(s,4,p[10],p[11]);
        if(p[12]==11) q[16]=1;
        break;
    case 0x101d:
        if(n<19) return 0;
        if(p[18]==6) { ONE(0x9e4dc,300); RUN(0xa1834); RUN(0x48694); }
        break;
    case 0x10ff:
        send(s,0x110f,1);
        s->service(0x97710,0x438370,s->config[117]==2?1000u*s->config[118]:0,0x8618c,0);
        memset(q,0,30); break;
    case 0x1100: initialize(s); break;
    case 0x1101:
        if(n<14) return 0;
        put_number(q,0); select_channel(s,p[10],p[11],word(p+12));
        ONE(0x87db0,channel(s));
        if(s->transition==3) s->transition=0;
        break;
    case 0x1103:
        if(n<12) return 0;
        if(RUN(0x3f1c8) && update_level(s,word(p+10))) RUN(0x95284);
        break;
    case 0x110c:
        if(n<16) return 0;
        scan_result(s,p); break;
    case 0x110d:
        if(s->standby==1 && s->config[94] && !s->awake) send(s,0x1123,0);
        break;
    case 0x1120:
        if(n<18) return 0;
        if(m[8]==4 || m[8]==3) break;
        m[8]=0;
        if(word(p+16)!=channel(s)) select_channel(s,p[12],p[14],word(p+16));
        if(word(p+10)==1) {
            scan_list(s);
            if(q[13]==2) memset(m,0,20);
            q[13]=1;
        } else q[13]=word(p+10)==2?2:0;
        break;
    default: return 0;
    }
    return 1;
}

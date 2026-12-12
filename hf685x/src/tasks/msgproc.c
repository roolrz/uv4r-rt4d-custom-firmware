#include "frame_format.h"
#include "service_pc.h"
#include "msgproc.h"
#include <string.h>

static unsigned word(const uint8_t *p) { return p[0]+256u*p[1]; }
static unsigned number(const uint8_t *p) { return word(p)|(word(p+2)<<16); }
static void put(uint8_t *p,unsigned v) { p[0]=v; p[1]=v>>8; }
static void put32(uint8_t *p,unsigned v) { put(p,v); put(p+2,v>>16); }

/* Distinct byte and halfword accesses matter for overlapping packet fields. */
#define PTR(a) (s->ram+((a)-0x400000))
#define B(a) (*PTR(a))
#define H(a) word(PTR(a))
#define SET(a,v) put(PTR(a),(v))
#define LONG(a,v) put32(PTR(a),(v))
#define RUN(fn) s->service(fn,0,0,0,0)
#define ONE(fn,a) s->service(fn,a,0,0,0)
#define TWO(fn,a,b) s->service(fn,a,b,0,0)

static void reply(MessageProcessor *s,unsigned id,unsigned type)
{
    int digital=id==0x623 || id==0x625;
    uint8_t m[16]={0};
    put(m,id==0x131?0x500:QUEUE_ENDPOINT_SP); put(m+2,digital?QUEUE_ENDPOINT_DIGITAL:QUEUE_ENDPOINT_ANALOG);
    put(m+4,digital?2:type); put(m+6,id); put(m+8,2);
    put(m+10,id==0x131?H(0x419ffc)|(H(0x41a002)<<8):0xff01);
    put(m+12,65535);
    s->post(number(PTR(0x42eb04)+(id==0x131?4:0)),m,digital?16:15);
}

static void clear_history(MessageProcessor *s)
{
    SET(0x41787c,0);
    memset(PTR(0x40087c),255,6);
}

static void clear_slot(MessageProcessor *s)
{
    SET(0x417872,0); SET(0x400488,0); SET(0x417742,0); SET(0x417724,0);
    SET(0x4178e4,0); SET(0x417856,0); SET(0x4178e6,0);
}

static void clear_flag(MessageProcessor *s)
{
    if(H(0x422c56)==2) {
        ONE(PC_AUDIO_CLEAR_FLAGS,2); RUN(0x8289c);
    }
}

static void configure_slot(MessageProcessor *s,const uint8_t *p)
{
    SET(0x417882,p[0]); SET(0x417858,p[2]); B(0x417864)=p[3];
    SET(0x4176c8,p[4]); B(0x400937)=B(0x400936)=p[5];
    SET(0x41787e,0); SET(0x41772c,0);
    SET(0x41787a,p[1]==5?4:p[1]); B(0x417878)=p[1]==5;
    SET(0x400488,0); SET(0x417724,0); SET(0x4178e4,0); SET(0x417856,0);
    SET(0x417742,0); SET(0x4178e6,0); SET(0x417876,0); SET(0x411c04,0);
    RUN(0x3e6a4); clear_history(s);
}

static void frame_start(MessageProcessor *s,unsigned id,const uint8_t *p,unsigned bytes)
{
    if(id==0x100 || id==0x101) {
        SET(0x4176ac,1);
        memcpy(PTR(0x41772e),p,bytes);
        B(0x417888)=p[8]; B(0x400936)=B(0x400937);
        if(id==0x100) {
            memcpy(PTR(0x417744),p+10,bytes-10);
            unsigned extended=(p[3]>>6)&1;
            SET(0x417742,extended); SET(0x422a24,extended); SET(0x417872,1);
            B(0x4178de)=B(0x41788c)=0;
            if(extended) {
                const uint8_t *q=PTR(0x417744);
                SET(0x417724,q[1]&7); SET(0x400488,q[3]);
                SET(0x417854,((q[1]&7)<<5)|(q[3]<<8));
                SET(0x417726,(q[2]<<8)|q[5]); SET(0x417728,(q[4]<<8)|q[7]);
            }
        }
    } else {
        SET(0x4176ca,0); memcpy(PTR(0x41772e),p,10);
        B(0x417888)=p[11]; B(0x400936)=id==0x103?p[10]>>4:B(0x400937);
        SET(0x4176ac,1);
    }
    SET(0x417740,1);
    if(!H(0x417974)) { ONE(0x4beac,1); ONE(0x463e4,id<=0x101); }
    if(id==0x100 && H(0x417872)==1) { ONE(PC_AUDIO_SET_AUX_FLAGS,2); RUN(0x82888); }
}

static int digital_frame(MessageProcessor *s,unsigned id,unsigned type,const uint8_t *p,unsigned n)
{
    unsigned bytes=(n+1)&~1u;
    if((id>=0x100 && id<=0x109 && bytes>128) ||
       (id==0x100 && bytes<10) || (id==0x101 && bytes<10) ||
       (id>=0x102 && id<=0x104 && bytes<12) || (id==0x105 && (bytes<4 || bytes>28)) ||
       (id==0x106 && bytes>22) || (id==0x109 && bytes<10) ||
       ((id==0x107 || id==0x51e || id==0x51f || id==0x626 || id==0x10b) && bytes<2) ||
       ((id==0x108 || id==0x624) && bytes<6)) return 0;
    SET(0x41773e,type); SET(0x41773c,n);
    if((H(0x411c08)==1 || !number(PTR(0x411c08))) && id>=0x101 && id<=0x103) {
        RUN(0x4ae70); clear_flag(s);
        SET(0x417738,0); SET(0x417884,0); B(0x417865)=0;
        SET(0x417874,0); SET(0x41787e,0);
        TWO(PC_RF_SET_WIDTH,3,1); SET(0x417874,1);
    }
    switch(id) {
    case 0x100: case 0x101: case 0x102: case 0x103: case 0x104:
        frame_start(s,id,p,bytes); break;
    case 0x105:
        SET(0x4176ac,1); SET(0x4176fa,p[1]>>4); SET(0x400874,p[1]&15);
        SET(0x4176e0,p[0]); B(0x417888)=p[3];
        memcpy(PTR(0x4176e2),p+4,bytes-4); SET(0x417740,10); break;
    case 0x106:
        memcpy(PTR(0x4176cc),p,bytes); ONE(0x40ba8,0x4176cc); break;
    case 0x107: SET(0x417854,word(p)); break;
    case 0x108:
        SET(0x417872,p[1]);
        if(!p[1]) return 1;
        SET(0x4176ca,p[0]>>7); SET(0x41772a,p[0]&127);
        SET(0x417870,p[3]>>4); SET(0x417742,p[3]&15); B(0x417864)=p[5];
        if(p[1]==1 && (p[3]>>4)==1) ONE(PC_AUDIO_SET_FLAGS,2);
        if(p[1]==1 && !(p[3]>>4)) { clear_slot(s); clear_flag(s); }
        break;
    case 0x109:
        if((word(p)&0x3f00)==0x3000) SET(0x417740,9);
        memcpy(PTR(0x41772e),p,bytes);
        B(0x417888)=p[8]; B(0x4178de)=B(0x41788c)=0; break;
    case 0x10b: {
        unsigned count=word(p);
        if(count>4) return 1;
        if(bytes<2+10*count || !s->blocks) return 0;
        s->blocks(p+2,count);
        B(0x4178de)=0; B(0x41788c)=count; return 1;
    }
    case 0x51e: B(0x417888)=p[0]; SET(0x4176de,p[1]); RUN(0x45b48); break;
    case 0x51f:
        SET(0x41787e,p[0]);
        if(!p[0]) {
            B(0x417865)=0; SET(0x40087a,255); SET(0x400878,65535); clear_history(s);
        }
        break;
    case 0x521:
        RUN(0x109f8); SET(0x41a00a,1); SET(0x40095e,255); SET(0x417876,0);
        clear_history(s); RUN(0x10a08); break;
    case 0x622: RUN(0x433a8); reply(s,0x623,type); break;
    case 0x624: configure_slot(s,p); reply(s,0x625,type); break;
    case 0x626: B(0x417864)=p[0]; break;
    default: id=0; break;
    }
    SET(0x417886,id);
    return 1;
}

static int coded(unsigned type) { return type==2 || type==3; }

static unsigned tone_index(MessageProcessor *s,unsigned type,unsigned value)
{
    if(type==1) {
        for(unsigned i=0;i<51;i++) if(H(0x4003a8+2*i)==value) return i;
        return 51;
    }
    for(unsigned i=0;i<104;i++) if(number(PTR(0x400208+4*i))==value) return i;
    return 104;
}

/* The two tone descriptors share the same lookup table but have distinct
 * direction flags. The second descriptor also carries a level. */
static int apply_tones(MessageProcessor *s)
{
    unsigned a=H(0x41a020),b=H(0x41a002);
    unsigned ia=H(0x41b26a),ib=H(0x41b256);
    if((coded(a) && ia>104) || (coded(b) && ib>104)) return 0;
    if(b==1) {
        int32_t hz=number(PTR(0x419ffc));
        SET(0x422d06,1); SET(0x422d08,hz);
        unsigned gain=hz>19000?512:hz<=6899?0x1213:H(0x4010c0+2*((hz-6500)/300));
        SET(0x422d0a,gain);
    } else if(coded(b)) {
        unsigned code=number(PTR(0x400068+4*ib));
        LONG(0x419ffc,code); SET(0x422d06,b); LONG(0x422d0c,code);
        SET(0x422d10,b-2); SET(0x422d0a,0x1213);
    } else if(!b) { SET(0x422d06,0); SET(0x422d0a,0x1213); }
    if(a==1) { SET(0x422cfc,1); SET(0x422cfe,H(0x41a01c)); }
    else if(coded(a)) {
        unsigned code=number(PTR(0x400068+4*ia));
        LONG(0x41a01c,code); SET(0x422cfc,a); LONG(0x422d00,code); SET(0x422d04,a-2);
    } else if(!a) SET(0x422cfc,0);
    return 1;
}

static unsigned signed_pair(const uint8_t *p)
{
    /* Both halves are loaded with LDRSH before the OR. */
    return (unsigned)(int16_t)word(p)|(word(p+2)<<16);
}

static void analog_settings(MessageProcessor *s,const uint8_t *p)
{
    unsigned a=p[8],b=p[9],first=signed_pair(p+10),second=signed_pair(p+14);
    SET(0x417f08,p[0]); SET(0x4176ac,p[0]==4?3:p[0]<=3?p[0]:0);
    SET(0x41a016,p[1]); SET(0x41a00e,p[2]==4 || p[2]==5?2:p[2]);
    SET(0x419ff8,p[3]); SET(0x419ffa,p[4]); SET(0x417b94,p[5]);
    SET(0x417f06,word(p+6)); SET(0x41a020,a); SET(0x41a002,b);
    LONG(0x41a01c,first); LONG(0x419ffc,second);
    if(a==1 || coded(a)) SET(0x41b26a,tone_index(s,a,first));
    if(b==1 || coded(b)) SET(0x41b256,tone_index(s,b,second));
    SET(0x417efc,p[18]+1); SET(0x417b9c,p[19]);
    unsigned action=word(p+20);
    if(a!=1 && (action==1 || action==2)) action=a?4:0;
    SET(0x417efe,action);
    int value=(int16_t)word(p+22);
    SET(0x401126,16); SET(0x417b96,value); SET(0x417b98,word(p+24));
    int level=word(p+6)==1?(45*value)>>7:(int32_t)((unsigned)(45*value)<<10)>>16;
    SET(0x41b254,level); SET(0x41b252,word(p+6)==1?(25*value)>>6:level); SET(0x41b250,level);
    SET(0x401086,word(p+26)); SET(0x401088,word(p+28));
    apply_tones(s);
}

static void analog_release(MessageProcessor *s)
{
    unsigned a=H(0x41a020),option=H(0x417b9c),variant=B(0x4176c2),action=H(0x417efe);
    if(option==1) {
        SET(0x417b9a,1);
        if(a>3) return;
        if(!variant || coded(variant)) {
            unsigned code;
            if(a==1) code=action==1 || action==2?action:action==3?6:action==4?5:4;
            else {
                if(H(0x422592)!=1) return;
                code=action==3?6:(a?action!=0:action==4)?5:4;
            }
            ONE(0x4ba44,code);
        } else if(variant==1) TWO(0x4bb18,H(coded(a)?0x422588:0x42258c),0);
        return;
    }
    if(a && !option) RUN(0x4c570);
    RUN(0x4ae48); RUN(PC_AUDIO_CLEAR_GATE3);
    if(H(0x417f08)==3 || H(0x417f08)==4) SET(0x4176ac,3);
    RUN(0x4e398); ONE(PC_AUDIO_CLEAR_AUX_FLAGS,1); SET(0x4011c0,0);
    TWO(0x3e548,1,1); TWO(0x3e548,0,1);
}

static int analog_frame(MessageProcessor *s,unsigned id,unsigned type,const uint8_t *p,unsigned n)
{
    switch(id) {
    case 0x120:
        SET(0x4176ac,2); LONG(0x42444c,0); LONG(0x425460,0); SET(0x4011c0,1);
        RUN(0x4e410); RUN(0x4ae70); TWO(0x3e548,1,4); TWO(0x3e548,0,4);
        TWO(PC_AUDIO_STREAM,0,8000); RUN(PC_AUDIO_SET_GATE3); break;
    case 0x121: analog_release(s); break;
    case 0x65e: {
        if(n<12) return 0;
        static const unsigned fields[]={0x400d82,0x4010be,0x400d84,0x4011bc,0x4011be,0x417efa};
        RUN(0x4e420);
        for(unsigned i=0;i<6;i++) SET(fields[i],word(p+2*i));
        reply(s,0x65f,type); break;
    }
    case 0x660:
        if(n<30) return 0;
        analog_settings(s,p); reply(s,0x661,type); break;
    case 0x662:
        RUN(0x4e420); SET(0x41a00a,1);
        TWO(0x3e548,0,1); TWO(0x3e548,1,1); break;
    case 0x663:
        TWO(0x3e548,0,0); TWO(0x3e548,1,0);
        if(H(0x4176ac)==2) {
            reply(s,0x131,1);
            if(H(0x417f08)==3 || H(0x417f08)==4) { SET(0x4176ac,3); ONE(0x4ab3c,1); }
            if(H(0x417efe)==1 || H(0x417efe)==2) RUN(0x49828);
            SET(0x41a00a,0); LONG(0x41802c,0);
        } else {
            SET(0x40095e,255); RUN(0x505c4); SET(0x41a00a,1); SET(0x417876,0);
        }
        break;
    case 0x664:
        if(n<12 || (coded(p[0]) && number(p+2)>104)) return 0;
        SET(0x41a020,p[0]); SET(0x41a002,p[1]);
        LONG(0x41a01c,number(p+2)); LONG(0x419ffc,number(p+6));
        B(0x41a001)=p[10]; B(0x41a000)=p[11];
        /* Final codes use the previously selected indices at 0x41b26a/256. */
        return apply_tones(s);
    }
    return 1;
}

int process_frame(MessageProcessor *s,const uint8_t *m,unsigned size)
{
    if(!s || !s->service || !s->post || !m || size<10) return 0;
    unsigned n=word(m+8),source=word(m),type=word(m+4),id=word(m+6);
    if(10+((n+1)&~1u)>size) return 0;
    if(source==QUEUE_ENDPOINT_DIGITAL) return digital_frame(s,id,type,m+10,n);
    if(source==QUEUE_ENDPOINT_ANALOG) return analog_frame(s,id,type,m+10,n);
    return 0;
}

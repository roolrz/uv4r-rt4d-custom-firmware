#include "service_pc.h"
#include "session.h"
#include <string.h>

static unsigned half(const uint8_t *p)
{
    return p[0]+256u*p[1];
}

static void save_options(Session *s,unsigned flag)
{
    if(s->store) s->storage_result=nv_write(s->store,504,s->editable+50,100);
    else s->router->service(0x841cc,504,100,0x425950,flag);
}

/* 0x5bc84. Runtime level conversion uses two selectable reference pairs. */
void session_apply_level(Session *s,unsigned value)
{
    if(value>16) return;
    unsigned alternate=s->ref_select==1;
    unsigned first=s->level_ref[alternate][0],second=s->level_ref[alternate][1];
    unsigned mode=s->codec_mode;
    s->level_a=value?first+value/3-4:8;
    if(!mode || mode==2 || mode==3) {
        if(value) second+=8-value/2;
        if(mode==2) {
            if(second>=46 && second<=50) second=50;
            if(second<=43) second=44;
        } else second=second<51?51:second>70?70:second;
        s->level_b=second;
    } else {
        second=second<45?45:second>53?53:second;
        s->level_b=value?second+value/2:90;
    }
}

/* 0x5f26c */
static int apply_gain(Session *s,unsigned value)
{
    static const uint8_t steps[]={191,173,149,147,146,145,144,137,132,131};
    static const uint16_t words[]={0x7860,0x4860,0x3860,0x60};
    if(s->codec_mode==0 || s->codec_mode==2 || s->codec_mode==3) {
        if(value>=sizeof steps) return 0;
        s->gain_step=steps[value];
    } else {
        if(value>=4) return 0;
        s->gain_word=words[value];
        if(s->codec_bank<2) s->bank_gain[s->codec_bank]=words[value];
        s->router->service(0x491e8,0,0,0,0);
    }
    return 1;
}

/* The half-duplex gain paths use distinct limits and share two replies. */
static unsigned gain_code(unsigned i)
{
    return i+(i>=13?4:0)+(i>=26?3:0)+(i>=38?4:0);
}

static int audio_options(Session *s,unsigned id,const uint8_t *p,unsigned n)
{
    Router *r=s->router;
    unsigned receive=id==0x12ec || id==0x133b || id==0x1340;
    unsigned ok=0;
    if(n<15 || (id==0x133f && n<18) || ((id==0x1334 || id==0x133b || id==0x1340) && n<16))
        return 0;
    if(r->module==(receive?4:3)) goto finish;
    if(id==0x126e || id==0x12ec) {
        if(p[2]!=1 && p[2]!=2) goto finish;
        for(unsigned i=0;i<2;i++)
            if(p[i]>25 && (!receive || p[i]<30 || p[i]>39)) goto finish;
        unsigned offset=receive?17:15;
        memcpy(s->global_audio+(offset-15),p,2);
        if(s->global_record) memcpy(s->global_record+offset,p,2);
        if(s->store && s->global_record) s->storage_result=nv_write(s->store,502,s->global_record,26);
        else r->service(0x841cc,502,26,0x42dae6,1);
        r->service(receive?PC_AUDIO_SELECT_TX:PC_AUDIO_SELECT_RX,p[0],p[1],0,0);
    } else if(id==0x133f) {
        for(unsigned i=0;i<6;i+=3) if(p[i]>1 || p[i+1]>127 || p[i+2]>63) goto finish;
        for(unsigned i=0;i<2;i++) {
            memcpy(s->audio_params+5+10*i,p+3*i,3);
            memcpy(s->codec+6+10*i,p+3*i,3);
        }
        r->service(PC_AUDIO_STREAM,2,0,0,0);
    } else {
        unsigned limit=id==0x133b?46:31;
        if(p[0]>limit || p[1]>63 || p[2]>limit || p[3]>63) goto finish;
        if(id==0x1340) {
            for(unsigned i=0;i<2;i++) {
                memcpy(s->audio_params+3+10*i,p+2*i,2);
                memcpy(s->codec+4+10*i,p+2*i,2);
            }
            r->service(PC_AUDIO_STREAM,7,0,0,0);
        } else if(receive) {
            r->service(PC_AUDIO_SET_TX_PAIR0,gain_code(p[0]),p[1],0,0);
            r->service(PC_AUDIO_SET_TX_PAIR1,gain_code(p[2]),p[3],0,0);
            if(r->module==3 || s->audio_rx==1) r->service(PC_AUDIO_APPLY_TX,0,0,0,0);
        } else {
            r->service(PC_AUDIO_SET_RX_PAIR0,p[0],p[1],0,0);
            r->service(PC_AUDIO_SET_RX_PAIR1,p[2],p[3],0,0);
            if(r->module==4 || s->audio_tx==2) r->service(PC_AUDIO_APPLY_RX,0,0,0,0);
        }
    }
    ok=1;
finish:
    session_confirm(s,receive?0x12ed:0x126f,ok);
    return 1;
}

static unsigned be32(const uint8_t *p)
{
    return ((uint32_t)p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3];
}

static void signal_report(Session *s,unsigned mode)
{
    unsigned id=mode==4?0x135b:mode==3?0x1331:0x127e;
    unsigned n=mode==4?4:mode==3?3:2;
    uint8_t m[16]={0,4,0,3,2,0,id,id>>8,n,0,mode>=1 && mode<=4};
    if(mode==1) m[11]=s->receiver_flag;
    if(mode>=2 && mode<=4) {
        m[12]=255;
        for(unsigned j=0;j<7;j++) {
            uint8_t high=s->samples[0][j],low=s->samples[1][j];
            if(high>m[11]) m[11]=high;
            if(low<m[12]) m[12]=low;
        }
        m[13]=s->sample_status;
    }
    m[n+10]=m[n+11]=255;
    s->post(m,n+12);
}

/* 0x5e00c resolves only the first 32 channel keys, with slot zero as
 * fallback. Each 16-byte name immediately precedes its channel record. */
static void zone_report(Session *s)
{
    const uint8_t *cfg=s->book->config;
    const uint8_t *keys=cfg+10054+50*s->zone;
    unsigned count=0;
    while(count<16 && half(keys+2*count)) count++;
    unsigned size=1+18*count;
    uint8_t m[301]={0,4,0,3,2,0,0xd1,0x12,size,size>>8,count};
    for(unsigned i=0;i<count;i++) {
        unsigned id=half(keys+2*i),ix=0;
        for(unsigned j=0;j<32;j++) if(id<=32767 && channel_query(s->book,j,0)==id) { ix=j; break; }
        const uint8_t *q=cfg+CHANNEL_BASE+CHANNEL_SIZE*ix;
        uint8_t *out=m+11+18*i;
        out[0]=i+1; out[1]=q[2]; memcpy(out+2,q-16,16);
    }
    m[10+size]=m[11+size]=255;
    s->post(m,12+size);
}

static void groups_report(Session *s)
{
    unsigned count=s->group_count;
    if(count>60) return; /* stock allocation is an eight-bit length */
    unsigned n=count?1+4*count:0;
    uint8_t m[253]={0,4,0,3,2,0,0xcf,0x12,n,0,count};
    for(unsigned i=0;i<count;i++) for(unsigned j=0;j<4;j++)
        m[11+4*i+j]=s->group_ids[i]>>(24-8*j);
    m[n+10]=m[n+11]=255;
    s->post(m,n+12);
}

/* SP type 2. The caller supplies the payload after the ten-byte header.
 * Keep reply codes explicit where the firmware shares them across requests. */
int session_options(Session *s,unsigned id,const uint8_t *p,unsigned n)
{
    if(!s->post || !s->editable || !s->book || s->book->config!=s->editable ||
       s->book->size<CONFIG_SIZE || !p || n<12 || (n==12 && id!=0x12cc)) return 0;
    Router *r=s->router;
    uint8_t *cfg=s->editable;
    p+=10;
    unsigned reply=id+1,status=1,save=0;
    unsigned a=half(p),b=n>=16?half(p+2):0;
    int busy=r->module!=0 && r->module!=2;
    switch(id) {
    case 0x127d: signal_report(s,p[0]); return 1;
    case 0x12a6: {
        unsigned num=p[0],offset=6064+34*((num-1)&255);
        uint8_t m[34]={0,4,0,3,2,0,0xa7,18,22,0,num>=1 && num<=32 && !r->module};
        m[12]=cfg[offset+1];
        memcpy(m+16,cfg+offset+18,16);
        m[32]=m[33]=255;
        s->post(m,sizeof m);
        return 1;
    }
    case 0x12ca: {
        unsigned index=s->alternate?s->secondary:s->active;
        if(r->scan) status=5;
        else if(r->inhibit) status=6;
        else if(busy) status=3;
        else if(channel_query(s->book,index,1)!=1) status=2;
        else if(p[0]>32) status=4;
        else {
            if(13u+4u*p[0]>n) return 0;
            s->group_count=p[0];
            for(unsigned i=0;i<p[0];i++) {
                unsigned id=be32(p+1+i*4);
                s->group_ids[i]=id && id<=0x16776415?id:1;
            }
        }
        break;
    }
    case 0x12cc:
        if(r->scan) status=5;
        else if(r->inhibit) status=6;
        else if(r->module==3) status=3;
        else {
            if(s->alternate) s->alternate=7;
            cfg[136]=1;
            r->service(0x48578,0,0,0,0);
            session_confirm(s,reply,1);
            r->service(0x9e4dc,10,0,0,0);
            r->service(0xa1834,0,0,0,0);
            r->service(0x5f8bc,0,0,0,0);
            return 1;
        }
        break;
    case 0x12e0:
        if(r->scan || r->inhibit || busy || !p[0] || p[0]>4) status=0;
        else {
            if(p[0]&1) r->service(0x5e4e8,0,0,0,0);
            if(p[0]==2 || p[0]==3) r->service(0x5e768,0,0,0,0);
            if(p[0]==4) r->service(0x5e7b8,0,0,0,0);
            session_confirm(s,reply,1);
            r->service(0x9e4dc,2000,0,0,0);
            r->service(0xa1834,0,0,0,0);
            r->service(0x48694,0,0,0,0);
            return 1;
        }
        break;
    case 0x12e2: {
        static const uint8_t tones[]={0,20,22,19,18,35,36,25,40,41,42,43,44,45,46,47,29};
        if(n<16) return 0;
        if(r->scan || r->inhibit || busy) { status=0; break; }
        if(b!=65535) s->tone_level=b;
        if(p[0]>=sizeof tones) { status=0; break; }
        if(p[0]) s->prompt_override=1;
        session_prompt(r,tones[p[0]]);
        break;
    }
    case 0x131f: return 1; /* 0x5b610 returns immediately */
    case 0x1321:
        if(n<21) return 0;
        if(!s->secondary_flag) status=0;
        else {
            memcpy(s->aux_request,p,9);
            r->service(0x834a4,0,9,0,0);
        }
        break;
    case 0x1332:
        session_confirm(s,reply,1);
        if(p[0]<=4) s->debug_mode=p[0];
        if(p[0]==3) r->service(0x5ede8,0,0,0,0);
        else if(p[0]==255) {
            s->debug_mode=0;
            r->service(0x9e4dc,1000,0,0,0);
            r->service(0xa1834,0,0,0,0);
            r->service(0x58b08,0,0,0,0);
        }
        return 1;
    case 0x1349:
        if(n<15) return 0;
        if(r->module==3 || (s->codec_mode && s->codec_mode!=2 && s->codec_mode!=3)) status=0;
        else if(p[0]==125) s->reg125=256u*p[1]+p[2];
        else r->service(0x4c620,p[0],256u*p[1]+p[2],0,0);
        break;
    case 0x126e: case 0x12ec: case 0x1334: case 0x133b: case 0x133f: case 0x1340:
        return audio_options(s,id,p,n);
    case 0x1270: case 0x12c0: case 0x12ea: {
        unsigned ix=s->alternate?s->secondary:s->active;
        if(id!=0x1270 && n<14) return 0;
        if(busy || r->scan || r->inhibit || ix>=CHANNEL_COUNT) { status=0; break; }
        uint8_t *q=cfg+CHANNEL_BASE+ix*CHANNEL_SIZE;
        unsigned value=p[0];
        if(id==0x1270) {
            if(q[2]==2 || !half(q)) { status=3; break; }
            if(value>CONTACT_COUNT || (value && !cfg[CONTACT_BASE+CONTACT_SIZE*(value-1)])) {
                status=0; break;
            }
            q[38]=value;
        } else if(id==0x12c0) {
            if(!half(q) || q[2]!=1 || value>30) { status=0; break; }
            if(value) {
                unsigned key=cfg[164+50*(value-1)];
                if(!key || key==255) { status=0; break; }
            }
            q[41]=value;
        } else {
            if(q[2]!=2 || value>1 || p[1]>4) { status=0; break; }
            if(p[1]==1 || p[1]==2) {
                if(q[27]!=1) { status=0; break; }
                q[31]=p[1]-1;
            } else q[31]=0;
            q[32]=value; q[49]=p[1];
        }
        /* These handlers always submit page zero, including for ix >= 16. */
        if(s->store) s->storage_result=nv_write(s->store,546,cfg+CHANNEL_BASE-16,1072);
        else r->service(0x841cc,546,1072,0x428372,1);
        if(id==0x12c0) r->service(0x5a3c0,0,0,0,0);
        if(id==0x12ea) session_analog_config(s);
        break;
    }
    case 0x12e6:
        if(busy || r->scan || r->inhibit || p[0]>16) status=0;
        else {
            s->option147=p[0]; session_apply_level(s,p[0]); cfg[147]=p[0]; save=2;
        }
        break;
    case 0x12e8:
        if(r->module==3 || !apply_gain(s,p[0])) status=0;
        else { cfg[138]=p[0]; save=1; }
        break;
    case 0x135c:
        if(p[0]==255) {
            uint8_t m[13]={0,4,0,3,1,0,0x5e,0x13,1,0,s->option135c,255,255};
            s->post(m,sizeof m);
            return 1;
        }
        if(r->module==3 || r->module==4) status=0;
        else s->option135c=p[0]==1;
        break;
    case 0x1289: /* 0x61b7c, local ID in packed decimal representation */
        if(n<16) return 0;
        if(busy) status=3;
        else if((a | (b<<16))>0x16776415u) status=4;
        else if(memcmp(cfg+82,p,4)) { memcpy(cfg+82,p,4); save=1; }
        break;
    case 0x12c8: /* 0x645a8, prompt enable and two inverted mute bits */
        if(n<16) return 0;
        if(!b) cfg[96]=p[0];
        else if(b<=2 && a<=1) {
            unsigned bit=1u<<(b-1);
            cfg[140]=a ? cfg[140]&~bit : cfg[140]|bit;
        }
        save=1;
        break;
    case 0x12d2: /* 0x63dc8 */
        if(busy || p[0]>1) status=0;
        else { cfg[110]=2*p[0]; save=1; }
        break;
    case 0x12d8: /* 0x646c8 */
        if(n<14) return 0;
        if(busy || a>1) status=0;
        else { cfg[137]=a; save=2; }
        break;
    case 0x12da: /* 0x6472c */
        if(n<14) return 0;
        if(busy || a<3 || a>15) status=0;
        else { cfg[89]=a; save=2; }
        break;
    case 0x12de: /* 0x60f04, codec parameter block */
        if(n<16) return 0;
        if(busy || p[0]>4 || p[1]>4 || p[2]>4 || p[3]>4) status=0;
        else {
            for(unsigned i=0;i<4;i++) s->codec_levels[i]=s->codec[21+i]=p[i];
            r->service(0x841cc,819,184,0x425864,1);
        }
        break;
    case 0x12e4: /* 0x62074 */
        if(busy || r->scan || r->inhibit || p[0]>1) status=0;
        else { cfg[146]=s->option146=p[0]; save=1; }
        break;
    case 0x12f3: /* 0x60ff4 */
        if(n<16) return 0;
        if(busy || !p[0] || p[0]>4 || p[1]>4 || p[2]>30 || p[3]>31) status=0;
        else {
            /* 0x5bb68. Live slots are ordered 3,4,1,2. */
            unsigned slot=(p[0]+1)%4;
            memcpy(s->codec+43+3*(p[0]-1),p+1,3);
            s->codec_input[slot]=p[1];
            s->codec_pair[slot][0]=p[2];
            s->codec_pair[slot][1]=31-p[3];
            r->service(0x841cc,819,184,0x425864,1);
        }
        break;
    case 0x131c: /* 0x63c74 */
        if(busy) { reply=0x12e9; status=0; }
        else if(p[0]>1) status=0;
        else { cfg[139]=p[0]; save_options(s,1); s->option139=cfg[139]; }
        break;
    case 0x1323: case 0x136b: /* 0x64660 */
        reply=0x1324;
        if(r->module==3) status=0;
        else {
            s->data_mode=p[0];
            if(id==0x136b) s->data_options[p[0]!=1]=b?7:8;
        }
        break;
    case 0x1328: /* 0x641fc tests signed halfwords only against the upper limit */
        if(n<16) return 0;
        if(busy || r->scan || (int16_t)a>30 || (int16_t)b>30) status=0;
        else { cfg[91]=2*b; cfg[92]=2*a; save=2; }
        break;
    case 0x133c: /* 0x61880 */
        cfg[88]=(cfg[88]&254u)|(p[0]==1);
        save=2;
        break;
    case 0x1341: /* 0x63cec */
        if(n<16) return 0;
        if(busy) status=0;
        else { s->option_pair[0]=a; s->option_pair[1]=b; }
        break;
    case 0x134e: /* 0x6432c */
        if(n<14) return 0;
        if(r->module==3) status=3;
        else if(r->scan) status=5;
        else if(r->inhibit) status=6;
        else if(channel_query(s->book,s->active,CHANNEL_MODE)!=1) status=2;
        else s->scan_flags=p[0]*256u+p[1];
        break;
    case 0x1353: s->transition=p[0]; break;
    case 0x1363: /* 0x66268 */
        if(n<16) return 0;
        if(r->module==3 || r->module==4) status=0;
        else { s->pair_buffer[0]=b; s->pair_buffer[1]=a; }
        break;
    case 0x1367: /* 0x61068 */
        if(n<14) return 0;
        if(busy || a>1) status=0;
        else s->option_flags=(s->option_flags&~0x2000u)|(a<<13);
        break;
    case 0x1369: /* 0x610c0 */
        if(n<16) return 0;
        reply=0x1368;
        if(r->module==3 || r->module==4) status=0;
        else {
            s->indicator=s->codec[56]=p[0];
            s->digital_level=s->codec[31]=p[1];
            s->analog_indicator=s->codec[58]=p[2];
            s->analog_level=s->codec[57]=p[3];
        }
        break;
    case 0x136d: reply=0x127a; s->option_enabled=a&15; break;
    default: return 0;
    }
    if(save) save_options(s,save==1);
    session_confirm(s,reply,status);
    return 1;
}

/* Read-only SP replies. 0x12b4 swaps the two endpoint words. */
int session_query(Session *s,unsigned id)
{
    if(!s->post || !s->book || !s->book->config || s->book->size<CONFIG_SIZE) return 0;
    unsigned reply=id+1,n=2,index=s->active;
    uint8_t m[16]={0,4,0,3,2,0,reply,reply>>8};
    const uint8_t *cfg=s->book->config;
    switch(id) {
    case 0x12d0: zone_report(s); return 1;
    case 0x12ce: groups_report(s); return 1;
    case 0x12a2: {
        unsigned value=s->router->service(0x9bf84,0,0,0,0);
        m[1]=3; m[3]=4; m[10]=value; m[11]=value>>8;
        break;
    }
    case 0x125c:
        m[10]=channel_query(s->book,index,CALL_PERMISSION);
        m[11]=channel_query(s->book,index,CALL_OPTION);
        break;
    case 0x126c: n=1; m[10]=s->router->module; break;
    case 0x125e: n=1; m[10]=s->router->scan; break;
    case 0x1264: case 0x1266:
        n=4; memcpy(m+10,cfg+(id==0x1264?82:38),n); break;
    case 0x126a: {
        unsigned key=channel_query(s->book,index,CHANNEL_ID);
        m[10]=key && key!=UINT32_MAX && channel_query(s->book,index,CHANNEL_MODE)!=2;
        m[11]=m[10]?channel_query(s->book,index,CONTACT_NUMBER):255;
        break;
    }
    case 0x1276: m[10]=1; m[11]=s->router->ready_a==23?255:s->router->ready_a; break;
    case 0x12b3: {
        unsigned value=channel_query(s->book,index,35);
        m[1]=3; m[3]=4; m[10]=value; m[11]=value>>8;
        break;
    }
    case 0x12d6: m[10]=!!cfg[110]; break;
    default: return 0;
    }
    m[8]=n; m[10+n]=m[11+n]=255;
    s->post(m,n+12);
    return 1;
}

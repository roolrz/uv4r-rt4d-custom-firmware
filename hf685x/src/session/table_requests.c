#include "session.h"
#include <string.h>

static void save(Session *s,unsigned key,unsigned off,unsigned bytes,unsigned flag)
{
    if(s->store) s->storage_result=nv_write(s->store,key,s->editable+off,bytes);
    else s->router->service(0x841cc,key,bytes,0x42591e + off,flag);
}

static void save_channels(Session *s)
{
    for(unsigned i=0;i<2;i++) save(s,546+i,CHANNEL_BASE-16+1072*i,1072,0);
}

static int items(Session *s,unsigned clear,const uint8_t *p,unsigned n,unsigned index)
{
    static const unsigned width[]={0,5,0,0,16,32};
    uint8_t *cfg=s->editable;
    unsigned count=clear?0:p[0],pos=1;
    if(!clear && (!channel_query(s->book,index,0) || count>8)) return 0;
    for(unsigned i=0;i<count;i++) {
        if(pos>=n || p[pos]>5 || !width[p[pos]]) return 0;
        pos+=1+width[p[pos]];
        if(pos>n) return 0;
    }
    for(unsigned i=0;i<30;i++) {
        uint8_t *entry=cfg+164+i*50;
        entry[0]=0;
        memset(entry+18,255,32);
    }
    pos=1;
    for(unsigned i=0;i<count;i++) {
        uint8_t *entry=cfg+164+i*50;
        unsigned tag=p[pos++];
        entry[0]=i+1; entry[1]=tag; entry[2]=49+i;
        memcpy(entry+18,p+pos,width[tag]);
        pos+=width[tag];
    }
    if(clear) for(unsigned i=0;i<32;i++) cfg[CHANNEL_BASE+67*i+41]=0;
    s->router->service(0x5a3c0,0,0,0,0);
    if(clear) save(s,546,CHANNEL_BASE-16,1072,0);
    save(s,506,164,1500,1);
    return 1;
}

static unsigned tone_sequence(Session *s,const uint8_t *p,unsigned n)
{
    if(p[0]>1) return 0;
    s->audio_option=p[0];
    if(!p[0]) return 1;
    if(n<2 || !p[1] || p[1]>10 || n<2+2u*p[1]) return 0;
    for(unsigned i=0;i<p[1];i++) {
        unsigned tone=p[2+2*i],length=p[3+2*i];
        if((tone>13 && tone!=255) || length<20 || length>240) return 0;
    }
    for(unsigned i=0;i<p[1];i++) {
        unsigned tone=p[2+2*i];
        s->custom_tones[i][0]=tone==255?255:128+tone;
        s->custom_tones[i][1]=p[3+2*i]/20*20;
    }
    s->custom_count=p[1];
    return 1;
}

static void text_entry(Session *s,const uint8_t *p,unsigned n)
{
    unsigned ok=0;
    if(n<2 || p[0]>1 || !p[1] || p[1]>32) goto finish;
    uint8_t *q=s->text_table+62*(p[1]-1);
    if(!q[0]) goto finish;
    if(!p[0]) {
        unsigned len=q[1];
        if(len>16) goto finish;
        uint8_t m[31]={0,3,0,4,2,0,0x47,19,3,0,p[1],len};
        for(unsigned i=0;i<len;i++) m[12+i]=q[18+2*i];
        m[12+len]=q[50]; m[13+len]=m[14+len]=255;
        s->post(m,15+len);
        return;
    }
    if(n<4 || p[2]>16 || n<4u+p[2] || (s->router->module&253)) goto finish;
    q[1]=p[2];
    memset(q+18,0,16);
    for(unsigned i=0;i<p[2];i++) { q[18+2*i]=p[3+i]; q[19+2*i]=0; }
    q[50]=p[3+p[2]];
    if(s->store) s->storage_result=nv_write(s->store,1092,s->text_table,1984);
    else s->router->service(0x841cc,1092,1984,0x42d31a,1);
    ok=1;
finish:
    session_confirm(s,0x1346,ok);
}

/* 0x68764 produces a CCL request before the 0x134c acknowledgement. */
static void embedded(Session *s,const uint8_t *p,unsigned n)
{
    Router *r=s->router;
    unsigned ok=0;
    if(r->module==3 && r->reset==1 && channel_query(s->book,s->active,1)==1) {
        uint8_t m[52];
        memset(m,255,sizeof m);
        memcpy(m,(uint8_t[]){0,5,0,3,1,0,0xea,4,40,0},10);
        if(p[0]==1) {
            if(n<10 || p[1]>7) goto finish;
            m[10]=1; m[12]=p[1];
            for(unsigned j=0;j<8;j++) m[16+j]=p[2+(j^3)];
        } else {
            if(n<34) goto finish;
            m[10]=2; m[12]=p[1]; m[13]=p[2]; memcpy(m+14,p+3,31);
        }
        s->post(m,52); ok=1;
    }
finish:
    session_confirm(s,0x134c,ok);
}

static void variant(Session *s,unsigned mode,unsigned bank)
{
    Router *r=s->router;
    if(mode==255) {
        /* The ARM routine allocates and posts 14 bytes despite declaring
         * four payload bytes. Retain the posted span, never write past it. */
        uint8_t m[14]={0,4,0,3,2,0,0xba,18,4,0,s->codec_mode,0,s->board_id,0};
        s->post(m,14); return;
    }
    if(mode>3 || (bank>4 && bank!=255) || (r->module&253)) {
        session_confirm(s,0x12ba,0); return;
    }
    if(mode==s->codec_mode && (bank==255 || bank==s->codec_bank)) {
        session_confirm(s,0x12ba,1); return;
    }
    s->global_variant[0]=s->codec_mode=mode;
    if(bank!=255) s->global_variant[1]=s->codec_bank=bank;
    if(mode==1 && s->codec_bank>1) s->global_variant[1]=s->codec_bank=0;
    if(s->global_record) memcpy(s->global_record+19,s->global_variant,2);
    r->service(0x55ee8,0,0,0,0);
    if(s->store && s->global_record) s->storage_result=nv_write(s->store,502,s->global_record,26);
    else r->service(0x841cc,502,26,0x42dae6,1);
    session_confirm(s,0x12ba,1);
    r->service(0x48694,0,0,0,0);
}

int session_tables(Session *s,unsigned id,const uint8_t *message,unsigned size)
{
    if(!message || size<12 || !s->post || !s->editable || !s->book ||
       s->editable!=s->book->config || s->book->size<CONFIG_SIZE) return 0;
    Router *r=s->router;
    unsigned index=s->alternate?s->secondary:s->active;
    unsigned blocked=r->scan || r->inhibit || (r->module&253) || index>=CHANNEL_COUNT;
    unsigned n=size-12,ok=0,reply=id+1;
    if(!n && id!=0x135a) return 0;
    const uint8_t *p=message+10;
    switch(id) {
    case 0x1343: ok=tone_sequence(s,p,n); break;
    case 0x1345:
        if(!s->text_table) return 0;
        text_entry(s,p,n); return 1;
    case 0x134b: embedded(s,p,n); return 1;
    case 0x12b9: if(n<2) return 0; variant(s,p[0],p[1]); return 1;
    case 0x12c2: case 0x135a:
        reply=0x12c3;
        if(!blocked) ok=items(s,id==0x135a,p,n,index);
        break;
    case 0x12d4:
        if(!blocked && n>=2 && !p[1] && p[0]<=2 && channel_query(s->book,index,0)) {
            memcpy(s->editable+7168,(uint8_t[]){1,p[0],0},3);
            for(unsigned i=0;i<32;i++) s->editable[CHANNEL_BASE+67*i+43]=1;
            session_load_link(s,index);
            save_channels(s); save(s,511,7152,832,1); ok=1;
        }
        break;
    case 0x12f1: {
        if(n<2) return 0;
        unsigned value=p[0]+256u*p[1];
        if(!blocked && (!value || (value>=10 && value<=360))) {
            for(unsigned i=0;i<32;i++) s->editable[CHANNEL_BASE+67*i+9]=value/10;
            save_channels(s); session_load_timers(s,index); ok=1;
        }
        break;
    }
    default: return 0;
    }
    session_confirm(s,reply,ok);
    return 1;
}

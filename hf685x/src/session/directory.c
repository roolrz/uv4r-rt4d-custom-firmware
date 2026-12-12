#include "session.h"
#include <string.h>

enum { GROUP_BASE=6064, GROUP_SIZE=34, GROUP_COUNT=32 };
static uint8_t *contact(Session *s,unsigned i)
{
    return s->editable+CONTACT_BASE+CONTACT_SIZE*i;
}
static uint8_t *group(Session *s,unsigned i)
{
    return s->editable+GROUP_BASE+GROUP_SIZE*i;
}
static unsigned free_key(const uint8_t *p,unsigned stride,unsigned count)
{
    if(p[(count-1)*stride]) return 255;
    uint8_t taken[256]={0};
    for(unsigned i=0;i<count;i++) taken[p[i*stride]]=1;
    for(unsigned i=1;i<255;i++) if(!taken[i]) return i;
    return 255;
}

void session_save_contacts(Session *s)
{
    session_save_config(s,507,1664,1760,1);
    session_save_config(s,508,3424,1760,1);
    session_save_config(s,509,5184,880,1);
}
static void save_groups(Session *s)
{
    session_save_config(s,510,GROUP_BASE,GROUP_COUNT*GROUP_SIZE,1);
}

static void delete_contact(Session *s,unsigned ix,unsigned ordinal)
{
    unsigned key=contact(s,ix)[0];
    memmove(contact(s,ix),contact(s,ix+1),(199-ix)*22);
    memset(contact(s,199),0,22);
    session_save_contacts(s);
    unsigned changed=0;
    for(unsigned i=0;i<CHANNEL_COUNT && channel_query(s->book,i,0);i++)
        if(channel_query(s->book,i,17)==ordinal) {
            s->editable[CHANNEL_BASE+67*i+38]=1;
            changed=1;
        }
    if(changed) session_save_config(s,546,10836,1072,1);
    changed=0;
    for(unsigned i=0;i<32;i++) {
        uint8_t *g=group(s,i);
        if(!g[0]) continue;
        for(unsigned j=0;j<16;j++) if(g[18+j]==key) {
            g[1]--;
            memmove(g+18+j,g+19+j,15-j);
            g[33]=0; changed=1;
        }
    }
    if(changed) save_groups(s);
}

/* 0x66bf4. Reads use dense ordinals. A new contact returns a physical slot. */
static void contacts(Session *s,const uint8_t *p,unsigned n,uint8_t *m)
{
    unsigned op=p[0],ordinal=n>=4?p[2]:0;
    if(op==1) {
        unsigned count=0;
        for(unsigned i=0;i<200;i++) if(contact(s,i)[0]) count++;
        m[13]=count;
        for(unsigned i=0;i<count;i++) m[14+i]=i+1;
        return;
    }
    unsigned ix=contact_index(s->book,ordinal);
    if(op==2) {
        if(ix==255) { session_confirm(s,0x12be,0); m[8]=0; return; }
        uint8_t *c=contact(s,ix);
        memcpy(m+13,c,2); memcpy(m+15,c+18,4); memcpy(m+19,c+2,16);
        return;
    }
    m[10]=0;
    if(s->router->module) return;
    if(op==4) {
        if(ix==255 || ordinal==1) return;
        delete_contact(s,ix,ordinal);
    } else {
        unsigned off=op==3?4:6;
        if(n<off+20) return;
        unsigned type=p[off-2];
        const uint8_t *id=p+off;
        uint32_t value=id[0]|id[1]<<8|id[2]<<16|(uint32_t)id[3]<<24;
        if(type<1 || type>2 || !value || value>0x16776415) return;
        if(op==3) {
            if(contact(s,199)[0]) return;
            for(ix=0;ix<200 && contact(s,ix)[0];ix++);
            m[13]=ix+1;
        } else if(ix==255 || ordinal==1) return;
        uint8_t *c=contact(s,ix);
        c[0]=op==3?free_key(contact(s,0),22,200):ordinal;
        c[1]=type;
        memcpy(c+18,id,4);
        for(unsigned j=0;j<16;j++) c[2+j]=id[4+(j^1)];
        session_save_contacts(s);
    }
    m[10]=1;
}

static void delete_group(Session *s,unsigned key)
{
    for(unsigned i=0;i<256 && channel_query(s->book,i,0);i++)
        if(channel_query(s->book,i,18)==key) {
            session_save_config(s,546+i/16,10836+1072*(i/16),1072,1);
            session_save_config(s,546+i/16,10836+1072*(i/16),1072,0);
        }
    for(unsigned i=key;i<32;i++) if(group(s,i)[0]) group(s,i)[0]--;
    memmove(group(s,key-1),group(s,key),(32-key)*34);
    memset(group(s,31),255,34);
    group(s,31)[0]=group(s,31)[1]=0;
    save_groups(s);
}

/* 0x674e8. The add and replace operations filter references differently. */
static void groups(Session *s,const uint8_t *p,unsigned n,uint8_t *m)
{
    unsigned op=p[0],key=n>=4?p[2]:0;
    if(op<=2) {
        unsigned used=0;
        if(op==1) {
            while(used<32 && group(s,used)[0]) {
                m[14+used]=group(s,used)[0]; used++;
            }
        } else for(unsigned i=0;i<200;i++) {
            uint8_t *c=contact(s,i);
            if(c[0] && c[1]==2) m[14+used++]=c[0];
        }
        m[13]=used; return;
    }
    if(op==3) {
        if((s->router->module&253) || group(s,31)[0]) {
            s->router->service(0xa0a6c,0,0,0,0);
            m[10]=0; return;
        }
        if(key>16 || n<4+2*key) { m[10]=0; return; }
        unsigned i=0;
        while(i<32 && group(s,i)[0]) i++;
        uint8_t *g=group(s,i);
        g[0]=m[13]=i+1; g[1]=0;
        memcpy(g+2,(uint8_t[16]){196,126,124,84,32,0,49+i},16);
        for(unsigned j=0;j<key;j++) {
            unsigned ref=p[4+j*2];
            for(unsigned k=0;k<200;k++) {
                uint8_t *c=contact(s,k);
                if(c[0]==ref && c[1]!=2) ref=255;
            }
            if(ref!=255) g[18+g[1]++]=ref;
        }
    } else {
        if(op==4 && s->router->module) { m[10]=0; return; }
        unsigned i=0;
        while(i<32 && group(s,i)[0]!=key) i++;
        if(op==4) {
            if(i<32 && key && key<=32) delete_group(s,key);
            else m[14]=255;
            return;
        }
        if(n<6 || p[4]>16 || n<6u+2u*p[4]) { m[10]=0; return; }
        if(i<32) {
            unsigned used=0;
            uint8_t *g=group(s,i);
            g[1]=p[4];
            for(unsigned j=0;j<p[4];j++) {
                unsigned ref=p[6+2*j];
                for(unsigned k=0;k<200;k++) {
                    uint8_t *c=contact(s,k);
                    if(c[0]==ref && c[1]==2) { g[18+used++]=ref; break; }
                }
            }
        }
    }
    save_groups(s);
}

static void user_name(uint8_t *q,unsigned key)
{
    memcpy(q,(uint8_t[16]){'u',0,'s',0,'e',0,'r',0,32,0,
        48+key/100,0,48+key/10%10,0,48+key%10},16);
}

static void reverse_id(uint8_t *out,const uint8_t *in)
{
    for(unsigned i=0;i<4;i++) out[i]=in[3-i];
}

/* 0x62f74 and 0x5f040. Each bulk group owns a range of sixteen contacts. */
static void bulk(Session *s,const uint8_t *p,unsigned n)
{
    if(n<2 || !p[1] || p[1]>12) goto reject;
    unsigned index=p[1]-1;
    uint8_t *g=group(s,index);
    if(!p[0]) {
        if(n!=2) goto reject;
        uint8_t m[78]={0,4,0,3,2,0,0x57,19,2,0,p[1],0};
        if(g[0]) for(unsigned j=0;j<g[1] && j<16;j++) {
            if(!g[18+j]) continue;
            for(unsigned k=0;k<200 && m[11]<16;k++) {
                uint8_t *c=contact(s,k);
                if(c[0]==g[18+j] && c[1]==2) {
                    reverse_id(m+12+4*m[11]++,c+18);
                    m[8]+=4;
                }
            }
        }
        m[m[8]+10]=m[m[8]+11]=255;
        s->post(m,13); return;
    }
    if(n<3 || p[2]>16 || n!=3u+4u*p[2]) goto reject;
    for(unsigned j=0;j<p[2];j++) {
        const uint8_t *id=p+3+4*j;
        unsigned value=(uint32_t)id[0]<<24|id[1]<<16|id[2]<<8|id[3];
        if(!value || value>0x16776415) goto reject;
    }
    g[1]=p[2];
    if(!g[0]) {
        g[0]=free_key(group(s,0),34,32);
        memcpy(g+2,(uint8_t[16]){196,126,124,84,32,0,48+g[0]/10,0,48+g[0]%10},16);
    }
    for(unsigned i=0;i<p[2];i++) {
        unsigned pos=8+16*index+i;
        uint8_t *c=contact(s,pos);
        c[0]=g[18+i]=pos+1; c[1]=2;
        user_name(c+2,c[0]); reverse_id(c+18,p+3+4*i);
    }
    unsigned count=0;
    if(receive_group(s->book,s->active,s->group_ids,&count)) s->group_count=count;
    session_confirm(s,0x1356,1);
    return;
reject:
    session_confirm(s,0x1356,0);
}

/* 0x63210. The paired channel stores a one-based zone position. */
static unsigned paired(Session *s,const uint8_t *p,unsigned n)
{
    Router *r=s->router;
    unsigned ix=selected_channel(r->scan,s->alternate,s->active,s->secondary,s->scanning)&255;
    uint8_t *cfg=s->editable,*q=cfg+CHANNEL_BASE+67*ix;
    unsigned pos=q[47]+256u*q[48];
    if(!pos || pos>16 || s->zone>=16 || r->module==3 || !(q[0]|q[1])) return 0;
    const uint8_t *z=cfg+10052+50*s->zone+2*pos;
    unsigned key=z[0]+256u*z[1];
    if(!key || key==65535) return 0;
    for(unsigned i=0;i<256;i++) if(channel_query(s->book,i,0)==key) { ix=i; break; }
    q=cfg+CHANNEL_BASE+67*ix;
    unsigned digital=p[0]==1;
    if(digital?(n<27 || n>54):n!=18) return 0;
    if(digital) {
        q[2]=1; q[36]=p[1]; q[33]=(p[2]<<4)|p[3]; q[34]=p[4];
    } else {
        static const uint8_t mode[]={1,2,0,3,4};
        q[2]=2; q[24]=p[1]; q[32]=p[3];
        if(p[2]<5) { q[31]=p[2]==1; q[49]=mode[p[2]]; }
    }
    const uint8_t *f=p+(digital?5:4);
    uint32_t hz[2]={0};
    for(unsigned i=0;i<8;i++) hz[i/4]=(hz[i/4]<<8)|f[i];
    if(!channel_frequency(s->codec_mode,hz[0]) || !channel_frequency(s->codec_mode,hz[1])) return 0;
    reverse_id(q+20,f); reverse_id(q+16,f+4);
    q[7]=hz[0]!=hz[1];
    if(q[7]) q[34]=0;
    if(!digital) {
        q[29]=p[12]; q[30]=p[13]; q[27]=p[14]; q[28]=p[15];
        q[8]=p[16]; q[14]=p[17];
    } else {
        q[38]=1;
        if(p[13]!=3) {
            unsigned i=0;
            while(i<200 && contact(s,i)[0]) i++;
            if(i==200) i--;
            else {
                uint8_t *c=contact(s,i);
                c[0]=free_key(contact(s,0),22,200);
                user_name(c+2,c[0]);
            }
            contact(s,i)[1]=p[13];
            reverse_id(contact(s,i)+18,p+14);
            q[38]=i+1;
        }
        q[37]=p[18]; q[8]=p[19]; q[14]=p[20]; q[41]=0;
        if(p[21]) {
            unsigned i=0;
            while(i<30 && cfg[164+50*i] && cfg[165+50*i]) i++;
            if(i==30) i--;
            else {
                uint8_t *t=cfg+164+50*i;
                t[0]=free_key(cfg+164,50,30);
                memcpy(t+2,(uint8_t[16]){160,82,198,91,32,0,48+t[0]/10,0,48+t[0]%10},16);
            }
            cfg[165+50*i]=p[21];
            memset(cfg+182+50*i,255,32);
            memcpy(cfg+182+50*i,p+22,n-22);
            q[41]=i+1;
        }
    }
    if(r->module==4 && s->active==ix) {
        session_empty_notice(s,2,0x1014); s->setting=2; session_reselect(s,ix);
    }
    return 1;
}

int session_directory(Session *s,unsigned id,const uint8_t *message,unsigned size)
{
    if(!s || !s->editable || !s->book || s->book->config!=s->editable ||
       s->book->size<CONFIG_SIZE || !s->post || !message || size<12) return 0;
    const uint8_t *p=message+10;
    unsigned n=message[8]+256u*message[9];
    if(!n || n>size-10) return 0;
    switch(id) {
    case 0x1351: session_confirm(s,0x1352,paired(s,p,n)); return 1;
    case 0x1355: bulk(s,p,n); return 1;
    case 0x12aa: case 0x12ac: break;
    default: return 0;
    }
    unsigned op=p[0];
    if(!op || op>5) return 1;
    static const uint8_t lengths[2][6]={{0,204,25,4,3,3},{0,36,204,4,3,3}};
    unsigned len=lengths[id==0x12ac][op];
    uint8_t m[216];
    memset(m,255,sizeof m);
    memcpy(m,(uint8_t[]){0,4,0,3,2,0,id+1,18,len,0,1,0,op},13);
    if(id!=0x12ac || op!=5) m[len+11]=0;
    if(id==0x12aa) contacts(s,p,n,m);
    else groups(s,p,n,m);
    if(m[8]) s->post(m,len+12);
    return 1;
}

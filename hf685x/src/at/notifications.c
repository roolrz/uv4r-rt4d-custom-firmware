/* Reverse direction, SP events to AT frames. All storage is caller-owned. */
#include "events.h"
#include <string.h>

static void reverse4(uint8_t *out,const uint8_t *in)
{
    for (unsigned i=0;i<4;i++) out[i]=in[3-i];
}

static unsigned le16(const uint8_t *p)
{
    return p[0]+256u*p[1];
}

/* Returns zero for handlers still traced by address, -1 for a short record. */
int notification(EventState *s,unsigned event,uint8_t *packet,unsigned bytes)
{
    Controller *c=s->controller;
    uint8_t out[1024]={0};
    uint8_t *p=packet+10;
    unsigned n=bytes-10;
    uint8_t cmd=0,type=0,status=0;
    unsigned length=0;
#define NEED(amount) do { if (n<(unsigned)(amount)) return -1; } while (0)
    switch (event) {
    case 0x1010: case 0x1011:
        cancel_idle(s);
        cmd=6; type=2; length=9;
        status=c->secondary_selected ? 80 : 96;
        if (event==0x1010) {
            out[0]=3;
            memset(out+1,0xee,8);
        } else {
            NEED(11);
            out[0]=p[10];
            if (out[0]==3) {
                out[0]=4;
                memcpy(p,"\x15\x72\x77\x16",4);
            }
            reverse4(out+1,p);
            reverse4(out+5,p+4);
            s->call(0x48438,0,0);
        }
        break;
    case 0x1016: {
        unsigned mode=s->query_mode(1);
        if (mode!=2) {
            mode=s->query_mode(1);
            if (mode!=1) return 1;
        }
        cmd=6; type=2;
        if (p[0]!=2) {
            restart_idle(s);
            if (p[0]<=1) status=109;
            else if (p[0]==3) status=121;
            else if (p[0]==112 || p[0]==113) status=p[0];
            else return 1;
        } else {
            status=97; length=9;
            if (mode==2) {
                out[0]=3;
                memset(out+1,0xee,8);
            } else {
                NEED(11);
                out[0]=p[6];
                if (p[6]==3) {
                    out[0]=4;
                    memcpy(p+7,"\x15\x72\x77\x16",4);
                }
                reverse4(out+1,p+7);
                for (unsigned i=0;i<4;i++) out[i+5]=c->self_id>>(24-8*i);
            }
        }
        break;
    }
    case 0x101a:
        cmd=9; type=2; length=s->alternate_call ? 8 : 4;
        NEED(length);
        cancel_idle(s);
        memcpy(out,p,length);
        break;
    case 0x1101:
        NEED(5);
        s->flags.started=0;
        cmd=1; status=p[4]!=1;
        break;
    case 0x110c: {
        NEED(6);
        Request r;
        if (scan_call(c,&r,le16(p+4))) s->post(r.bytes,r.size);
        else {
            at_reply(s,6,2,109,NULL,0);
            restart_idle(s);
        }
        return 1;
    }
    case 0x1281: case 0x132c:
        if (event==0x1281) {
            cancel_idle(s);
            unsigned result=p[0]==7 ? 161 : p[0]==4 ? 162 : p[0]==6 ? 163 :
                p[0]==5 ? 164 : p[0]==11 ? 165 : 255;
            at_reply(s,10,2,result,NULL,0);
        } else at_reply(s,0x58,2,0,NULL,0);
        s->call(0x9e4dc,200,0);
        s->call(0xa1834,0,0);
        cmd=0x59; type=2; length=1;
        break;
    case 0x1284:
        at_reply(s,0x1a,0,0,NULL,0);
        s->enabled=1;
        restart_idle(s);
        return 1;
    case 0x12ab: case 0x12ad:
        NEED(4);
        cmd=event==0x12ab ? 0x38 : 0x39;
        if (p[2]==1 || (p[2]==2 && cmd==0x39)) {
            length=p[3]+1u;
            NEED(3+length);
            memcpy(out,p+3,length);
        } else if (p[2]==2) {
            NEED(25);
            length=22;
            if (p[4]==3) p[4]=4;
            memcpy(out,p+3,length);
        } else if (p[2]>=3 && p[2]<=5) {
            if (!le16(p)) status=1;
            else if (p[2]==3) { length=1; out[0]=p[3]; }
        } else return 1;
        break;
    case 0x04ec: cmd=7; type=2; length=1; out[0]=p[0]; break;
    case 0x1014: {
        unsigned reason=le16(packet+4);
        cmd=6; type=2;
        status=reason==1 ? 98 : reason==2 ? 111 :
               reason==115 || reason==116 ? reason : 255;
        c->active_call=0;
        break;
    }
    case 0x112a:
        cmd=3;
        status=p[0]!=1;
        if (s->pending_key==5) {
            uint8_t data[2]={5,!!s->inhibit};
            at_reply(s,0x3a,0,status,data,2);
            s->pending_key=255;
        }
        break;
    case 0x1138: case 0x12f0:
        cmd=s->flags.option ? 0x2b : 0x12;
        status=p[0]!=1;
        break;
    case 0x125d: cmd=0x28; length=1; out[0]=p[0]!=2 && p[1]!=0; break;
    case 0x125f: cmd=0x27; length=1; out[0]=p[0]==1; break;
    case 0x1265: NEED(4); cmd=0x24; length=4; memcpy(out,p,4); break;
    case 0x1267: NEED(4); cmd=0x25; length=4; reverse4(out,p); break;
    case 0x126b:
        cmd=0x22;
        status=!p[0];
        if (!status) { length=1; out[0]=p[1]; }
        break;
    case 0x126d:
        cmd=4;
        length=1;
        out[0]=p[0]==3 ? 2 : p[0]==4 ? 1 : 3;
        break;
    case 0x1275:
        cmd=0x10;
        if (p[0]!=1) { status=1; break; }
        NEED(11);
        if (p[2]==255) {
            length=9; out[0]=p[1]; memcpy(out+1,p+3,8);
        } else {
            length=5; out[0]=p[2]; memcpy(out+1,p+7,4);
        }
        break;
    case 0x1277:
        cmd=0x1a;
        status=p[1]<=6 ? 163 : p[1]<=22 ? 161 : p[1]<=30 ? 162 : 0;
        break;
    case 0x1278: case 0x1279:
        cmd=6; type=2; status=event==0x1278 ? 110 : 108;
        s->call(0x48438,0,0);
        c->active_call=0;
        break;
    case 0x127e:
        cmd=5; length=1; out[0]=p[1];
        status=p[0]==1 ? 0 : p[0]==3 ? 1 : 255;
        break;
    case 0x1283:
        if (p[0]!=4) return 1;
        cmd=0x29; status=p[1]==0 ? 1 : p[1]==1 ? 0 : 255; length=2;
        out[0]=4; out[1]=255;
        break;
    case 0x129b: case 0x129d:
        cmd=0x29;
        length=event==0x129b ? 11 : 162;
        out[0]=event==0x129b ? 1 : 2;
        memcpy(out+1,event==0x129b ? c->encoded : c->decoded,length-2);
        out[length-1]=255;
        break;
    case 0x12a3: cmd=0x34; length=2; memcpy(out,p,2); break;
    case 0x12a5:
        cmd=0x35;
        if (p[1]==1) {
            NEED(33); length=33; memcpy(out,p,length);
        } else if (p[1]==2) {
            NEED(35); length=35;
            memcpy(out,p,19); memcpy(out+19,p+27,3);
            memcpy(out+22,p+19,8); memcpy(out+30,p+30,5);
        } else status=1;
        break;
    case 0x12a7:
        cmd=0x36;
        if (!le16(p)) { status=1; break; }
        NEED(6);
        if (p[3] || p[4] || p[5]) return -1;
        length=1+p[2]; NEED(6+p[2]);
        out[0]=p[2]; memcpy(out+1,p+6,p[2]);
        break;
    case 0x12b4: cmd=0x3b; length=1; out[0]=p[0]; break;
    case 0x12ba:
        cmd=0x3f;
        if (le16(packet+8)==4) {
            NEED(4); length=2; out[0]=p[0]; out[1]=p[2];
        } else status=p[0]!=1;
        break;
    case 0x12bf:
        if (p[0]==1) restart_idle(s);
        else cancel_idle(s);
        return 1;
    case 0x12cf:
        cmd=0x85;
        length=le16(packet+8) ? 1+4*p[0] : 1;
        NEED(length);
        if (le16(packet+8)) memcpy(out,p,length);
        break;
    case 0x12d1:
        cmd=0x43; length=le16(packet+8);
        NEED(length);
        if (length>sizeof out) return -1;
        memcpy(out,p,length);
        break;
    case 0x12d7: cmd=0x46; length=1; out[0]=p[0]; break;
    case 0x12f8:
        if (!le16(p)) return 1;
        NEED(4); cmd=0xb1; status=le16(p+2)!=1;
        break;
    case 0x131b:
        NEED(4);
        cmd=0xbe; type=2; length=4;
        for (unsigned i=0;i<4;i++) out[i]=p[i^1];
        break;
    case 0x131e: NEED(9); cmd=0x54; type=2; length=9; memcpy(out,p,9); break;
    case 0x132d: cmd=0x59; type=2; length=1; out[0]=le16(p)==1; break;
    case 0x132e: cmd=6; type=2; status=117; break;
    case 0x1330: cmd=6; type=2; status=p[0]==1 ? 118 : 119; break;
    case 0x1331: NEED(3); cmd=5; length=2; memcpy(out,p+1,2); break;
    case 0x1347:
        if (p[1]==255) return -1;
        length=3+p[1]; NEED(length); cmd=0x5e; memcpy(out,p,length); break;
    case 0x1348: cmd=6; type=2; status=120; break;
    case 0x134d:
        cmd=0x60; type=2;
        if (p[0]==1) {
            NEED(14); length=10;
            out[0]=1; out[1]=p[2];
            reverse4(out+2,p+6); reverse4(out+6,p+10);
        } else if (p[0]==2) {
            NEED(35); length=34;
            out[0]=2; memcpy(out+1,p+2,33);
        } else return 1;
        break;
    case 0x1350:
        NEED(10); cmd=0x62; type=2; length=10;
        out[0]=p[8]; out[9]=p[9];
        reverse4(out+1,p); reverse4(out+5,p+4);
        if (p[8]==3) {
            const uint8_t group[]={4,0x16,0x77,0x72,0x15};
            memcpy(out,group,5);
        }
        break;
    case 0x1357:
        if (p[1]>63) return -1;
        length=2+4*p[1]; NEED(length); cmd=0x87; memcpy(out,p,length); break;
    case 0x135b: NEED(4); cmd=5; length=3; memcpy(out,p+1,3); break;
    case 0x135e: cmd=0x64; length=2; out[0]=p[0]; out[1]=255; break;
    case 0x135f: cmd=6; type=2; status=p[0]==1 ? 122 : 123; break;
    case 0x136c: cmd=6; type=2; status=124; break;
    default: return 0;
    }
#undef NEED
    at_reply(s,cmd,type,status,out,length);
    return 1;
}

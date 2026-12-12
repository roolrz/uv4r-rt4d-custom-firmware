/* Offline command -> SP mailbox translation. No physical side effects.
 * UNRESOLVED leaves the handler to the original model. INCOMPLETE indicates
 * an input that cannot safely be interpreted using the supplied buffer. */
#include "frame_format.h"
#include "requests.h"
#include <string.h>

enum Format { CUSTOM, BYTE, WORD, PAIR, FOUR, EMPTY, COPY };
typedef struct { uint16_t id; enum Format format; } Spec;
static const Spec spec[256]={
    [0x04]={0x126c,EMPTY}, [0x05]={0x127d,WORD},  /* RSSI */
    [0x0c]={MSG_POWER_SAVE,BYTE}, [0x10]={0x1274,WORD},  /* power save, contact */
    [0x13]={0x1262,PAIR}, [0x14]={0x1268,PAIR},  /* analog signalling */
    [0x15]={MSG_MONITOR,WORD}, [0x16]={0x12c0,WORD},
    [0x18]={0x1270,BYTE}, [0x1a]={0x1276,EMPTY},
    [0x22]={0x126a,EMPTY}, [0x24]={0x1264,EMPTY}, [0x25]={0x1266,EMPTY},
    [0x27]={0x125e,EMPTY}, [0x28]={0x125c,EMPTY},
    [0x2a]={0x1289,FOUR}, [0x2d]={0x128d,BYTE},  /* radio ID, slot */
    [0x34]={0x12a2,EMPTY}, [0x35]={0x12a4,BYTE}, [0x36]={0x12a6,BYTE},
    [0x37]={0x12a8,WORD}, [0x3b]={0x12b3,EMPTY}, [0x40]={0x12bb,BYTE},
    [0x42]={0x12cc,EMPTY}, [0x43]={0x12d0,EMPTY}, [0x44]={0x12d2,WORD},
    [0x45]={0x12d4,WORD}, [0x46]={0x12d6,EMPTY}, [0x47]={0x12d8,WORD},
    [0x48]={0x12da,WORD}, [0x49]={0x12de,FOUR}, [0x4a]={0x12e0,WORD},
    [0x4c]={0x12e4,WORD}, [0x4d]={0x12e6,WORD}, [0x4e]={0x12e8,WORD},
    [0x4f]={0x12ea,PAIR}, [0x52]={0x131c,WORD}, [0x53]={0x131f,WORD},
    [0x56]={0x1325,WORD}, [0x5d]={0x1343,COPY}, [0x5e]={0x1345,COPY},
    [0x65]={0x1361,EMPTY}, [0x66]={0x1363,FOUR}, [0x85]={0x12ce,EMPTY},
    [0xb0]={0x12f5,COPY}, [0xb1]={0x12f7,COPY}, [0xb2]={0x12fa,COPY},
    [0xb3]={0x12fd,COPY}, [0xb4]={0x12ff,COPY}, [0xb5]={0x1302,COPY},
    [0xb6]={0x1304,COPY}, [0xb7]={0x1307,COPY}, [0xb8]={0x130a,COPY},
    [0xb9]={0x130d,COPY}, [0xba]={0x1310,COPY}, [0xbb]={0x1312,COPY},
    [0xbc]={0x1314,COPY}, [0xbd]={0x1317,COPY}, [0xbe]={0x1319,COPY},
    [0xbf]={0x1335,COPY}, [0xc0]={0x1338,COPY}, [0xef]={0x1332,BYTE}
};

static enum Decision post(Request *r,unsigned id,const uint8_t *data,unsigned length)
{
    if (length>sizeof r->bytes-QUEUE_OVERHEAD) return INCOMPLETE;
    uint8_t header[QUEUE_HEADER_BYTES]={0,3,0,4,QUEUE_TYPE_REQUEST,0,id,id>>8,length,length>>8};
    r->message=id;
    if (id==0x12a8 || id==0x12aa || id==0x12ac) { header[1]=4; header[3]=3; }
    if (id==0x1363) header[8]=2; /* four bytes sent, two declared */
    memcpy(r->bytes,header,sizeof header);
    if (length) memcpy(r->bytes+10,data,length);
    r->bytes[10+length]=r->bytes[11+length]=255;
    r->size=QUEUE_OVERHEAD+length;
    return POST_MESSAGE;
}

static enum Decision word(Request *r,unsigned id,uint8_t value)
{
    const uint8_t data[2]={value,0};
    return post(r,id,data,2);
}

static enum Decision addressed(Request *r,const uint8_t *p,unsigned n)
{
    if (r->command==0x0a && (n&255)==2)
        return p[0]==5 && p[1]<=1 ? word(r,0x133c,p[1]) : REJECT;
    unsigned start=r->command==0x58 ? 0 : 1;
    if (n<start+4) return INCOMPLETE;
    unsigned type=start ? p[0] : 0;
    p+=start;
    uint32_t id=((uint32_t)p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3];
    if (!start && (!id || id>0x16776415)) return REJECT;
    static const uint8_t actions[]={0,7,4,6,5,11};
    uint8_t data[6]={p[3],p[2],p[1],p[0],255,255};
    if (!start || (type && type<6)) {
        data[4]=start ? actions[type] : 13;
        data[5]=0;
    }
    post(r,!start ? 0x132a : type==1 ? 0x1006 : 0x1007,data,6);
    r->bytes[4]=1;
    return POST_MESSAGE;
}

static int valid_tone(unsigned type,unsigned index)
{
    if (!type) return 1;
    return type<=3 && index>=1 && index<=(type==1 ? 51u : 104u);
}

static int valid_channel(const uint8_t *p)
{
    return (p[0]==1 || p[0]==3) && p[1]<=4 && p[2]<=1 &&
        valid_tone(p[11],p[12]) && valid_tone(p[13],p[14]);
}

static enum Decision update_channel(Request *r,uint8_t *p,unsigned n)
{
    if (p[0]==2) {
        if (n<18) return INCOMPLETE;
        if (!valid_channel(p+1) || p[16]>2 || p[17]>1) return REJECT;
    } else if (p[0]==1) {
        if (n<22) return INCOMPLETE;
        if (p[1]<1 || p[1]>2 || p[2]>15 || p[3]>15 || p[4]>1) return REJECT;
        if (p[13]==4) p[13]=3; /* stock mutates before the final range checks */
        else {
            uint32_t id=((uint32_t)p[14]<<24)|(p[15]<<16)|(p[16]<<8)|p[17];
            if (p[13]<1 || p[13]>2 || !id || id>0x16776415) return REJECT;
        }
        if (p[18]>32 || p[19]>2 || p[20]>1 || (p[21]&~4u)>1) return REJECT;
    } else return REJECT;
    return post(r,0x1351,p,n);
}

static enum Decision sms(Request *r,const uint8_t *p,unsigned n)
{
    if (n<5) return INCOMPLETE;
    uint8_t data[180]={0};
    uint32_t id=((uint32_t)p[1]<<24)|(p[2]<<16)|(p[3]<<8)|p[4];
    if (p[0]==2) {
        data[4]=3;
        memset(data,0xaa,4);
    } else {
        if ((p[0]!=1 && p[0]!=9) || !id || id>0x16776415) return REJECT;
        data[4]=p[0]==1 ? 1 : 2;
        for (unsigned i=0;i<4;i++) data[i]=p[4-i];
    }
    unsigned count=(n-5)&255;
    if (count>160) count=160;
    data[5]=3;
    data[7]=count;
    memcpy(data+18,p+5,count);
    post(r,0x1005,data,sizeof data);
    r->bytes[4]=1;
    return POST_MESSAGE;
}

static enum Decision group(Request *r,const uint8_t *p,unsigned n)
{
    int digital=r->command==0x2e;
    unsigned low=n&255;
    if (digital && low!=19 && low!=20) return NO_ACTION;
    if (!digital && n<20) return INCOMPLETE;
    if (p[0]!=1 || p[1]<1 || p[1]>16) return REJECT;
    uint8_t data[20]={0,p[1]-1,digital ? 1 : 2};
    if (digital) {
        if (!p[3] || p[3]>2 || p[4]>15 || (low==20 && p[5]>15)) return REJECT;
        data[3]=p[3];
        data[4]=p[4];
        data[5]=low==19 ? p[4] : p[5];
        memcpy(data+6,p+low-14,14);
    } else {
        if (p[4]>4 || p[5]>1 || !valid_tone(p[14],p[15]) ||
            !valid_tone(p[16],p[17])) return REJECT;
        memcpy(data+3,p+3,17);
    }
    return post(r,digital ? 0x128f : 0x1291,data,20);
}

static enum Decision items(Request *r,const uint8_t *p,unsigned n)
{
    static const uint8_t width[]={0,5,0,0,16,32};
    if (!p[0]) return post(r,0x135a,NULL,0);
    if (p[0]>30 || n>243) return INCOMPLETE;
    unsigned at=1;
    for (unsigned i=0;i<p[0];i++) {
        if (at>=n) return INCOMPLETE;
        unsigned tag=p[at++];
        if (tag>5 || !width[tag]) return REJECT;
        at+=width[tag];
    }
    return at==n ? post(r,0x12c2,p,n) : REJECT;
}

/* The two list handlers use the reverse endpoint order. Do not simulate
 * uninitialized trailing bytes or extend a copy beyond the declared count. */
static enum Decision list_request(Request *r,const uint8_t *p,unsigned n)
{
    unsigned op=p[0];
    uint8_t data[520]={op,0};
    if (op<1 || op>5) return NO_ACTION;
    if (r->command==0x38) {
        if (op==1) return post(r,0x12aa,data,2);
        if (n<2) return INCOMPLETE;
        data[2]=p[1];
        if (op==2 || op==4) return post(r,0x12aa,data,4);
        unsigned offset=op==3 ? 2 : 3;
        if (n<offset+20) return INCOMPLETE;
        if (op==5) data[4]=p[2];
        uint8_t *dest=data+offset*2;
        memcpy(dest,p+offset,4);
        for (unsigned i=4;i<20;i++) dest[i]=p[offset+(i^1)];
        return post(r,0x12aa,data,offset*2+20);
    }
    if (op<=2) return post(r,0x12ac,data,2);
    if (n<2) return INCOMPLETE;
    data[2]=p[1];
    if (op==4) return post(r,0x12ac,data,4);
    if (n<3) return INCOMPLETE;
    if (op==3) {
        if (p[1]!=p[2] || n<2u+p[1]) return INCOMPLETE;
        for (unsigned i=0;i<p[1];i++) data[4+2*i]=p[2+i];
        post(r,0x12ac,data,4+2*p[1]);
        r->bytes[8]=2;
        r->bytes[9]=0;
    } else {
        if (p[2]>n-3) return INCOMPLETE;
        data[4]=p[2];
        for (unsigned i=0;i<p[2];i++) data[6+2*i]=p[3+i];
        post(r,0x12ac,data,6+2*p[2]);
        r->bytes[8]=6+p[2];
        r->bytes[9]=(6+p[2])>>8;
        r->size=18+p[2];
    }
    return POST_MESSAGE;
}

enum Decision build_request(Request *r,uint8_t cmd,uint8_t *p,unsigned n,
                            uint8_t *alternate_call)
{
    r->command=cmd;
    r->size=r->message=0;
    if (n && !p) return INCOMPLETE;
    Spec f=spec[cmd];
    if (f.format==EMPTY) return post(r,f.id,NULL,0);
    if (f.format==COPY) return post(r,f.id,p,n);
    if (!n) return INCOMPLETE;
    if (f.format==WORD) return word(r,f.id,p[0]);
    if (f.format==BYTE) return post(r,f.id,p,1);
    if (f.format==PAIR) return n<2 ? INCOMPLETE : post(r,f.id,p,2);
    if (f.format==FOUR) return n<4 ? INCOMPLETE : post(r,f.id,p,4);
    uint8_t a=p[0], b=n>1 ? p[1] : 0;
    uint8_t data[4]={a,0,0,0};
    unsigned low=n&255;
    switch (cmd) {
    case 0x02: case 0x0b: { /* speaker and microphone gains */
        int mic=cmd==0x0b;
        if (low==1 || low==2) {
            data[1]=low==1 ? a : b;
            data[2]=low;
            return post(r,mic ? 0x12ec : 0x126e,data,3);
        }
        if (low==4) return post(r,mic ? 0x133b : 0x1334,p,4);
        if (low==6) return post(r,mic ? 0x1340 : 0x133f,p,mic ? 4 : 6);
        return NO_ACTION;
    }
    case 0x12: case 0x2b:
        if (low==7) return post(r,0x1358,p,7);
        r->command=0x12;
        if (low!=1 || (cmd==0x12 && a>2)) return REJECT;
        data[0]=5; data[1]=255;
        data[2]=cmd==0x2b ? (a<=9 ? a : 4) : (a==0 ? 4 : a==1 ? 0 : 9);
        return post(r,0x12ef,data,4);
    case 0x07: return sms(r,p,n);
    case 0x19: return items(r,p,n);
    case 0x2e: case 0x30: return group(r,p,n);
    case 0x38: case 0x39: return list_request(r,p,n);
    case 0x03: /* scan */
        data[0]=a==1; data[1]=2;
        return post(r,MSG_SCAN_REQUEST,data,2);
    case 0x0a: case 0x58: return addressed(r,p,n);
    case 0x0d: return n<8 ? INCOMPLETE : post(r,0x1260,p,8);
    case 0x0e:
        data[0]=a==1 ? 1 : 255; data[1]=255;
        return post(r,MSG_CHANNEL_PERMISSION,data,2);
    case 0x17:
        data[0]=1; data[1]=a==255 ? 0 : a==1 || a==2 ? a : 255;
        return post(r,MSG_CHANNEL_POWER,data,2);
    case 0x2c:
        data[0]=a==1;
        return post(r,0x128b,data,1);
    case 0x3c: /* color code */
        data[2]=low==2 ? b : 255;
        return post(r,0x12b5,data,4);
    case 0x3d:
        data[0]=low; data[1]=a; data[2]=low==2 ? b : 0;
        return post(r,0x12b7,data,3);
    case 0x3f:
        data[1]=low==1 ? 255 : b;
        return post(r,0x12b9,data,2);
    case 0x41:
        if (a>1 || (low==2 && b>2)) return REJECT;
        data[2]=low==2 ? b : 255; data[3]=low==2 ? 0 : 255;
        return post(r,0x12c8,data,4);
    case 0x4b: /* single tone */
        data[0]=low==1 ? a : b;
        data[2]=low==1 ? 255 : a; data[3]=low==1 ? 255 : 0;
        return post(r,0x12e2,data,4);
    case 0x50:
        if (n<2) return INCOMPLETE;
        data[0]=b; data[1]=a;
        return post(r,0x12f1,data,2);
    case 0x51:
        if (low==4 && a>=1 && a<=4) return post(r,0x12f3,p,4);
        if (low==2 && a==5) return word(r,0x1367,b);
        if (low==5 && b<=24 && p[2]<=24 && p[3]<=24 && p[4]<=24)
            return post(r,0x1369,p+1,4);
        return REJECT;
    case 0x54: return low==9 ? post(r,0x1321,p,9) : REJECT;
    case 0x55:
        if (a==1 || a==2) return word(r,0x1323,a);
        if (a!=0xf0 && a!=0xf1) return REJECT;
        *alternate_call=a&1;
        return ACCEPT;
    case 0x57:
        if (n<2) return INCOMPLETE;
        data[2]=b;
        post(r,0x1328,data,4);
        /* Stock posts only 14 bytes despite declaring four payload bytes.
         * Keep the two unsent bytes inside our own full-size buffer. */
        r->size=14;
        return POST_MESSAGE;
    case 0x5c:
        if (n<4) return INCOMPLETE;
        if (a>=16 || p[2]>=16) return REJECT;
        data[0]=b; data[1]=a; data[2]=p[3]; data[3]=p[2];
        return post(r,0x1341,data,4);
    case 0x60:
        if ((a==1 && n==10) || (a==2 && n==34)) return post(r,0x134b,p,n);
        return REJECT;
    case 0x61: {
        static const uint8_t allowed[]={7,40,41,52,53,71,72,78,79,77,81,84,85,99,101,103,117,120,125};
        if (n!=3 || !memchr(allowed,a,sizeof allowed)) return REJECT;
        return post(r,0x1349,p,3);
    }
    case 0x62: return n==2 && a<=1 && b<=1 ? post(r,0x134e,p,2) : REJECT;
    case 0x63: return a<=1 ? word(r,0x1353,a) : REJECT;
    case 0x64: return a<=1 || a==255 ? post(r,0x135c,p,1) : REJECT;
    case 0x67: return a<=1 ? word(r,0x1365,a) : REJECT;
    case 0x81:
        if (n<2) return INCOMPLETE;
        if (b && (low<3 || low>34)) return REJECT;
        if (low<2 || low>243) return INCOMPLETE;
        post(r,0x1272,p,low);
        r->bytes[10+low]=n==low ? 0x10 : p[low];
        return POST_MESSAGE;
    case 0x82:
        if ((low!=20 && low!=21) || !a || a>2 || b>15 || (low==21 && p[2]>15))
            return REJECT;
        if (p[low-9]!=1 && p[low-9]!=2 && p[low-9]!=4) return REJECT;
        if (low==21) return post(r,0x12c4,p,21);
        post(r,0x12c4,p,20);
        memmove(r->bytes+13,r->bytes+12,20);
        r->bytes[12]=b;
        r->bytes[8]=21;
        r->size=33;
        return POST_MESSAGE;
    case 0x83:
        if (n<17) return INCOMPLETE;
        return valid_channel(p) ? post(r,0x12c6,p,17) : REJECT;
    case 0x84:
        if (a>60 || n<1u+4u*a) return INCOMPLETE;
        return post(r,0x12ca,p,1+4*a);
    case 0x86: return update_channel(r,p,n);
    case 0x87:
        if (n<2) return INCOMPLETE;
        return a<=1 && b>=1 && b<=12 ? post(r,0x1355,p,n) : REJECT;
    default: return UNRESOLVED;
    }
}

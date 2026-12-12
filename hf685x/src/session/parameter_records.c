#include "service_pc.h"
#include "session.h"
#include <string.h>

/* Offline mirrors only. Both banks use an 84-byte stride. The final field
 * of a row lies at +102, so the header must be included in the allocation. */
static unsigned get16(const uint8_t *p)
{
    return p[0]+256u*p[1];
}

static void put16(uint8_t *p,unsigned value)
{
    p[0]=value; p[1]=value>>8;
}

static void exchange_record(uint8_t *row,uint8_t *wire,int write)
{
    static const uint8_t offsets[]={30,102,28,32,58,60,90,92,62,64,94,96};
    for(unsigned i=0;i<8;i++) {
        if(write) row[27-i]=wire[i];
        else wire[i]=row[27-i];
    }
    for(unsigned i=0;i<12;i++) {
        unsigned shift=i==3?6:i<3?2:0;
        if(write) put16(row+offsets[i],wire[8+i]<<shift);
        else wire[8+i]=get16(row+offsets[i])>>shift;
    }
}

static int signed_levels(Session *s,uint8_t *p,unsigned n)
{
    ParameterRecords *t=s->records;
    Router *r=s->router;
    if(!p[0]) {
        uint8_t m[19]={0,4,0,3,2,0,9,19,7};
        for(unsigned i=0;i<2;i++) {
            int value=(int16_t)t->signed_level[i];
            unsigned magnitude=value<0?-value:value;
            m[11+3*i]=value>=0;
            m[12+3*i]=magnitude>>8;
            m[13+3*i]=magnitude;
        }
        m[17]=m[18]=255; s->post(m,sizeof m);
        return 1;
    }
    unsigned ok=0;
    if(p[0]==1 && n==7 && !r->scan && !r->inhibit && !(r->module&253)) {
        int a=(int16_t)(p[2]*256+p[3]),b=(int16_t)(p[5]*256+p[6]);
        if(p[1]<=1 && p[4]<=1 && a<=0x2bf2 && b<=0x2bf2) {
            t->signed_level[0]=p[1]?a:-a;
            t->signed_level[1]=p[4]?b:-b;
            put16(s->codec+112,t->signed_level[0]);
            put16(s->codec+114,t->signed_level[1]);
            r->service(0x841cc,819,184,0x425864,1);
            ok=1;
        }
    }
    session_confirm(s,0x1308,ok);
    return 1;
}

/* 0x7c4c4 checks both words before any of the three records are changed. */
static int valid_frequency(unsigned variant,unsigned bank,uint32_t hz)
{
    if(bank==1) {
        if(variant==0) return hz>=300000000 && hz<=660000000;
        if(variant==1) return hz>=400000000 && hz<=520000000;
        if(variant==2) return (hz>=300000000 && hz<=580000000) ||
                              (hz>=760000000 && hz<=1160000000);
        if(variant==3) return (hz>=300000000 && hz<=560000000) ||
                              (hz>=740000000 && hz<=1120000000);
    } else {
        if(variant==0 || variant==2) return hz>=18000000 && hz<300000000;
        if(variant==1) return (hz>=134000000 && hz<=174000000) ||
                              (hz>=200000000 && hz<=260000000);
        if(variant==3) return hz>=16000000 && hz<300000000;
    }
    return 0;
}

static int frequencies(Session *s,const uint8_t *p,unsigned length)
{
    uint8_t ack[16]={0,4,0,3,2,0,0xf8,18,4,0,1,0,0,0,255,255};
    if(length<2 || p[0]>1 || p[1]<1 || p[1]>2) goto finish;
    uint8_t *bank=s->records->bank[p[1]-1];
    if(!p[0]) {
        unsigned count=bank[18];
        if(count>13) goto finish;
        uint8_t m[119]={0,4,0,3,2,0,0xf9,18,3+8*count,0,0,p[1],count};
        for(unsigned i=0;i<count;i++) for(unsigned j=0;j<8;j++)
            m[13+i*8+j]=bank[84*i+20+(j^3)];
        m[13+8*count]=m[14+8*count]=255;
        s->post(m,15+8*count);
        return 1;
    }
    if(length<27 || length>=35 || p[2]!=3 || (s->router->module&253)) goto finish;
    for(unsigned i=0;i<6;i++) {
        const uint8_t *b=p+3+i*4;
        uint32_t hz=((uint32_t)b[0]<<24)|(b[1]<<16)|(b[2]<<8)|b[3];
        if(!valid_frequency(s->codec_mode,p[1],hz)) goto finish;
    }
    for(unsigned i=0;i<3;i++) for(unsigned j=0;j<8;j++)
        bank[84*i+20+(j^3)]=p[3+8*i+j];
    ack[12]=1;
finish:
    s->post(ack,sizeof ack);
    return 1;
}

void session_enter_records(Session *s)
{
    Router *r=s->router;
    if(r->secondary_status==4 || r->ready_a!=23) return;
    if(s->alternate==1) {
        s->alternate=10;
        session_reselect(s,s->secondary);
        s->deferred_id=0x12f5;
        return;
    }
    if(s->alternate==10) s->alternate=0;
    r->secondary_status=2;
    if(r->waiting==1) session_carrier_notice(s,0);
    session_close_output(s);
    r->service(0x5aba4,1,0,0,0);
    r->service(PC_RF_UPDATE_FLAGS,238,0,0,0);
}

static int record_mode(Session *s,unsigned value)
{
    Router *r=s->router;
    unsigned ok=!r->scan && !r->inhibit && r->module!=3 && value<=1;
    if(ok && value) { r->module=0; session_enter_records(s); }
    else if(ok && r->secondary_status==2) {
        r->secondary_status=s->records->active_b=0;
        r->service(0x5aba4,0,0,0,0);
        s->records->active_a=0;
        session_action(s,0x11fd,s->records->action,32);
        session_action(s,0x11ff,s->records->action,32);
        session_action(s,0x11fb,s->records->action,32);
        session_action(s,0x1201,s->records->action,32);
        s->reselect=1;
        s->alternate=0;
        session_reselect(s,s->active);
    }
    session_confirm(s,0x12f6,ok);
    return 1;
}

/* Stage a synchronous request for the external peripheral service.
 * The observer sees a copy in ParameterRecords.action, never a host pointer. */
static int stage_record(Session *s,unsigned id,const uint8_t *p,unsigned n)
{
    ParameterRecords *t=s->records;
    Router *r=s->router;
    unsigned success=0;
    if(p[0]>1 || r->secondary_status!=2) goto done;
    if(id==0x1310 && (r->scan || r->inhibit || r->module==3)) goto done;
    if(id==0x1319 && (r->module&253)) goto done;
    if(!p[0]) {
        if(id==0x12fd) t->active_a=0;
        if(id==0x1319) t->active_b=0;
        session_action(s,id==0x12fd?0x11ff:id==0x1302?0x11fd:id==0x1310?0x11fb:0x1201,t->action,32);
        success=1;
        goto done;
    }
    if(n<4 || !p[1] || p[1]>2) goto done;
    uint8_t *bank=t->bank[p[1]-1];
    unsigned ix=id==0x12fd?p[2]:p[3];
    if(id==0x1310) {
        if(n<7 || (p[2]!=1 && p[2]!=3)) goto done;
    } else if(ix<1 || ix>3 || (id==0x12fd?p[3]>2:p[2]>1)) goto done;
    const uint8_t *row=bank+(id==0x1310?0:84*(ix-1));
    uint8_t *m=t->action;
    memset(m,0,32);
    if(id==0x1310) {
        for(unsigned i=0;i<4;i++) m[10+i]=p[6-i];
    } else memcpy(m+10,row+(id==0x1319?24:20),4);
    memcpy(m+14,bank+(id==0x1302?14:16),2);
    unsigned command;
    switch(id) {
    case 0x12fd:
        t->active_a=1;
        memcpy(m+16,row+(p[3]==0?30:p[3]==1?102:28),2);
        m[18]=1; memcpy(m+26,row+36,4);
        command=0x11fe; t->action_size=32;
        break;
    case 0x1302:
        memcpy(m+16,row+28,2); memcpy(m+20,row+32,4);
        command=p[2]?0x120c:0x11fc; t->action_size=28;
        break;
    case 0x1310:
        m[16]=140; m[18]=p[2]; command=0x11fa; t->action_size=22;
        break;
    default:
        t->active_b=1; memcpy(m+16,row+56,2);
        m[18]=1; m[20]=p[2]; m[22]=10; command=0x1200; t->action_size=26;
    }
    session_action(s,command,m,t->action_size);
    success=1;
done:
    session_confirm(s,id+1,success);
    return 1;
}

/* 0x7d7e8 uses 0x130f in the header, but posts to the queue as 0x12f9. */
static int frequency_table(Session *s,const uint8_t *p,unsigned n)
{
    unsigned ok=0;
    if(n<2 || !p[1] || p[1]>2 || p[0]>1) goto done;
    uint8_t *bank=s->records->bank[p[1]-1];
    if(!p[0]) {
        unsigned count=bank[1112];
        if(count>20) goto done;
        uint8_t m[95]={0,4,0,3,2,0,15,19,3+4*count,0,0,p[1],count};
        for(unsigned i=0;i<4*count;i++) m[13+i]=bank[1114+(i^3)];
        m[13+4*count]=m[14+4*count]=255;
        if(s->records->queue) s->records->queue(0x12f9,m,15+4*count);
        else s->post(m,15+4*count);
        return 1;
    }
    if(n<15 || p[2]<3 || p[2]>20 || (n-3)/4!=p[2] || (s->router->module&253)) goto done;
    for(unsigned i=0;i<p[2];i++) {
        const uint8_t *q=p+3+4*i;
        uint32_t hz=((uint32_t)q[0]<<24)|(q[1]<<16)|(q[2]<<8)|q[3];
        if(!valid_frequency(s->codec_mode,p[1],hz)) goto done;
    }
    for(unsigned i=0;i<4u*p[2];i++) bank[1114+(i^3)]=p[3+i];
    ok=1;
done:
    session_confirm(s,0x130e,ok);
    return 1;
}

static int record_pair(Session *s,const uint8_t *p,unsigned n)
{
    Router *r=s->router;
    unsigned ok=0;
    if(n<5 || p[0]>1 || !p[1] || p[1]>2 || !p[2] || p[2]>13 ||
       (p[3]!=1 && p[3]!=9) || (p[4]!=1 && p[4]!=3)) goto done;
    uint8_t *bank=s->records->bank[p[1]-1];
    if(p[2]>bank[1112]) goto done;
    unsigned offset=84*(p[2]-1)+58+(p[3]==9?4:0)+(p[4]==3?32:0);
    if(!p[0]) {
        uint8_t m[19]={0,4,0,3,2,0,22,19,7};
        memcpy(m+10,p,5);
        m[15]=bank[offset]; m[16]=bank[offset+2]; m[17]=m[18]=255;
        s->post(m,sizeof m);
        return 1;
    }
    if(n!=7 || (r->module&253) || r->scan || r->inhibit || s->alternate) goto done;
    if(r->secondary_status==2) {
        put16(bank+offset,p[5]); put16(bank+offset+2,p[6]);
    } else {
        memset(s->live_levels,p[5],10); memset(s->live_levels+10,p[6],10);
        s->level_ref[0][0]=p[5]; s->level_ref[0][1]=p[6];
    }
    ok=1;
done:
    session_confirm(s,0x1315,ok);
    return 1;
}

static unsigned measure_word(Session *s)
{
    Router *r=s->router;
    unsigned repeat=!s->codec_mode || s->codec_mode==2 || s->codec_mode==3;
    unsigned value=0;
    for(unsigned i=0;i<(repeat?3u:1u);i++) {
        value=r->service(0x4c69c,0,0,0,0);
        if(repeat) {
            r->service(0x9e4dc,10,0,0,0);
            r->service(0xa1834,0,0,0,0);
        }
    }
    return value;
}

static int measure(Session *s)
{
    Router *r=s->router;
    if(r->secondary_status==2 && r->module!=3) {
        unsigned value=measure_word(s);
        if(value!=65535) {
            uint8_t m[14]={0,4,0,3,2,0,19,19,2,0,value,value>>8,255,255};
            s->post(m,sizeof m);
            return 1;
        }
    }
    session_confirm(s,0x132f,0);
    return 1;
}

int session_records(Session *s,unsigned id,const uint8_t *message,unsigned size)
{
    if(!s->records || !s->post || !message || size<12 || !s->book || !s->book->config ||
       s->book->size<CONFIG_SIZE) return 0;
    ParameterRecords *t=s->records;
    Router *r=s->router;
    unsigned n=message[8];
    if(n>size-12) return 0;
    uint8_t p[23]={0};
    memcpy(p,message+10,n>sizeof p?sizeof p:n);
    unsigned length,header=2,count=0;
    switch(id) {
    case 0x130d: return frequency_table(s,message+10,n);
    case 0x1312: return measure(s);
    case 0x1314: return record_pair(s,p,n);
    case 0x1361: {
        int value=(int16_t)r->service(0x98dd8,0,0,0,0);
        if((int)get16(t->bank[0]+2)!=value) {
            put16(t->bank[0]+2,(uint16_t)value);
            r->service(0x841cc,818,1194,0x42dcfe,1);
        }
        session_confirm(s,0x1362,1);
        return 1;
    }
    case 0x12f5: return n?record_mode(s,p[0]):0;
    case 0x12f7: return frequencies(s,message+10,n);
    case 0x12fd: case 0x1302: case 0x1310: case 0x1319: return n?stage_record(s,id,p,n):0;
    case 0x1317:
        r->service(0x841cc,818,1194,0x42dcfe,1);
        r->service(0x841cc,1091,1194,0x42e1b3,1);
        session_confirm(s,0x1318,1);
        r->service(0x9e4dc,1000,0,0,0);
        r->service(0xa1834,0,0,0,0);
        r->service(0x48694,0,0,0,0);
        return 1;
    case 0x12fa: case 0x12ff: length=3; break;
    case 0x1304: length=4; header=3; count=3; break;
    case 0x1307: return signed_levels(s,p,n);
    case 0x130a: length=5; header=4; count=3; break;
    case 0x1335: length=12; break;
    case 0x1338: length=23; header=3; count=13; break;
    default: return 0;
    }
    unsigned success=0;
    if(n<header || p[0]>1 || !p[1] || p[1]>2 ||
       (count && (!p[2] || p[2]>count)) || (id==0x130a && p[3]>2)) goto done;
    int write=p[0],offline_bank=r->secondary_status==2;
    if(write && (n!=length || r->scan || r->inhibit || (r->module&253) || s->alternate)) goto done;
    uint8_t *bank=t->bank[p[1]-1],*row=bank+(count?(p[2]-1)*84:0);
    if(id==0x1338) {
        exchange_record(row,p+3,write);
    } else if(id==0x1335) {
        if(write) { put16(bank+14,p[2]*4); put16(bank+16,p[3]*4); }
        else { p[2]=get16(bank+14)>>2; p[3]=get16(bank+16)>>2; memset(p+4,0,8); }
    } else if(count) {
        unsigned offset=id==0x1304?32:p[3]==0?30:p[3]==1?102:28;
        unsigned shift=id==0x1304?6:2;
        unsigned value=p[header]<<shift;
        if(!write) p[header]=get16(row+offset)>>shift;
        else if(offline_bank) put16(row+offset,value);
        else if(id==0x1304) t->live_scale=value;
        else s->power_value=value;
    } else {
        unsigned slot=id==0x12fa?2:1,offset=slot==2?16:14;
        if(!write) p[2]=(offline_bank?get16(bank+offset):t->live_word[slot-1])>>2;
        else {
            unsigned mode=channel_query(s->book,s->active,CHANNEL_MODE);
            if(offline_bank) put16(bank+offset,p[2]*4);
            else if(slot==1 && mode!=1) goto done;
            r->service(PC_RF_SET_CORRECTION,p[2]*4,slot,0,0);
            if(!offline_bank) {
                unsigned field=r->status==1 || channel_query(s->book,s->active,2)==2?4:3;
                r->service(PC_RF_SET_TX_FREQ,channel_query(s->book,s->active,field),mode,0,0);
                r->service(0x5d5b0,1,0,0,0);
            }
        }
    }
    if(!write) {
        uint8_t m[35]={0,4,0,3,2,0,id+2,(id+2)>>8,length};
        memcpy(m+10,p,length);
        m[10+length]=m[11+length]=255;
        s->post(m,12+length);
        return 1;
    }
    success=1;
done:
    session_confirm(s,id+1,success);
    return 1;
}

/* 0x404cc. Reflected CRC-16, no final complement. */
static unsigned packet_crc(const uint8_t *p,unsigned n)
{
    unsigned crc=0xffff;
    while(n--) {
        crc^=*p++;
        for(unsigned k=0;k<8;k++) crc=(crc>>1)^((crc&1)?0x8408:0);
    }
    return crc;
}

static void save_bank(Session *s,unsigned index)
{
    unsigned key=index?1091:818;
    if(s->store) s->storage_result=nv_write(s->store,key,s->records->bank[index],1194);
    else s->router->service(0x841cc,key,1194,index?0x42e1b3:0x42dcfe,1);
}

static void serial_crc(ParameterRecords *t,uint8_t *m,unsigned n)
{
    put16(m+n,packet_crc(m,n));
    t->serial(m,n+2);
}

static int serial_error(ParameterRecords *t,unsigned id)
{
    uint8_t m[16]={0,43,0,3,2,0,90,17,4,0,0,0,id,id>>8};
    serial_crc(t,m,14);
    return 1;
}

static const uint8_t fields[]={8,16,10,12,14,18};

/* 0x7af64 / 0x7b68c. Compact format combines pairs of 16-bit values
 * into one word. The original ORs the upper byte with the second value. */
static void bank_copy(uint8_t *bank,uint8_t *data,unsigned write,unsigned compact)
{
    uint8_t *out,*in;
    for(unsigned i=0;i<6;i++) {
        out=bank+fields[i]; in=data+2*i;
        if(write) memcpy(out,in,2);
        else memcpy(in,out,2);
    }
    for(unsigned i=0;i<13;i++) {
        uint8_t *row=bank+20+84*i,*wire=data+12+84*i;
        out=write?row:wire; in=write?wire:row;
        memcpy(out,in,84);
        if(compact) for(unsigned base=38;base<=70;base+=32) {
            for(unsigned k=base;k<base+8;k+=4) {
                if(write) {
                    out[k+2]=in[k+1]; out[k+1]=out[k+3]=0;
                } else {
                    out[k+1]|=in[k+2]; out[k+2]=out[k+3]=0;
                }
            }
        }
    }
}

static int transfer_bank(Session *s,unsigned id,const uint8_t *message,unsigned size)
{
    ParameterRecords *t=s->records;
    Router *r=s->router;
    int write=id==0x11ca || id==0x122a;
    unsigned end=write?1118:14;
    if(size<end+2) return 0;
    if(packet_crc(message,end)!=get16(message+end)) return serial_error(t,write?id:0x11c8);
    uint8_t *bank=t->bank[0];
    int match=!memcmp(message+10,bank+4,4);
    if(write) {
        r->service(PC_IND_OUTPUT0_200,1,0,0,0);
        t->dirty=1;
        if(match) {
            bank_copy(bank,(uint8_t *)message+14,1,id==0x122a);
            save_bank(s,0);
        }
        uint8_t reply[16]={0,41,0,3,2,0,203,17,4,0,match};
        serial_crc(t,reply,14);
    } else {
        if(!s->level) r->service(PC_IND_OUTPUT0_500,0,0,0,0);
        r->service(PC_IND_OUTPUT1_200,1,0,0,0);
        if(!match) return 1;
        r->service(0x768b8,2,0,0,0);
        uint8_t reply[1120]={0,41,0,3,2,0,201,17,84,4,1};
        bank_copy(bank,reply+14,0,id==0x1220);
        serial_crc(t,reply,1118);
    }
    return 1;
}

static void persist_table(Session *s,unsigned table,unsigned page,unsigned offset)
{
    static const unsigned key[]={0,503,504,505,506,507,510,511,512,513,545,546,562,1092};
    static const unsigned length[]={0,50,100,14,1500,4400,1088,832,4,128,800,2144,3240,1984};
    static const uint8_t final[]={0,1,1,1,10,40,8,1,1,0,1,16,1,8};
    if(table==9) {
        for(unsigned j=0;j<2;j++) session_save_config(s,513+page*2+j,offset+64*j,64,0);
        return;
    }
    if(page+1!=final[table]) return;
    switch(table) {
    case 5: session_save_contacts(s); break;
    case 11:
        session_save_config(s,546,10836,1072,0);
        session_save_config(s,547,11908,1072,0); break;
    case 12: case 13:
        if(s->store) s->storage_result=nv_write(s->store,key[table],
            table==12?s->records->extra:s->text_table,length[table]);
        else s->router->service(0x841cc,key[table],length[table],
            table==12?0x42c672:0x42d31a,table==13);
        break;
    default: session_save_config(s,key[table],offset,length[table],0); break;
    }
}

/* 0x7a4ac / 0x7a788. The read reply stores the CRC high byte first. */
static int transfer_table(Session *s,unsigned write,const uint8_t *message,unsigned size)
{
    static const unsigned base[]={0,0,50,150,164,1664,6064,7152,7984,7988,10036,10836,27988,31228};
    static const unsigned stride[]={0,50,100,14,150,110,136,832,4,128,800,134,3240,248};
    static const unsigned pages[]={0,1,1,1,10,40,8,1,1,16,1,16,1,8};
    ParameterRecords *t=s->records;
    if(!s->book || !s->editable || s->editable!=s->book->config || s->book->size<CONFIG_SIZE) return 0;
    unsigned end=write?10+get16(message+8):22;
    if(end<(write?18u:22u) || end+2>size) return 0;
    if(packet_crc(message,end)!=get16(message+end)) return serial_error(t,write?0x1144:0x1145);
    const uint8_t *h=message+(write?10:14);
    unsigned bytes=(unsigned)get16(h)*get16(h+6),table=get16(h+2),page=get16(h+4)-1;
    if(bytes>3240 || (write && bytes>end-18)) return 0;
    int valid=table && table<=13;
    uint8_t *record=NULL;
    if(valid) {
        if(page>=pages[table] || bytes>stride[table]) return 0;
        record=table==12?t->extra:table==13?s->text_table:s->editable+base[table];
        if(!record) return 0;
        record+=stride[table]*page;
    }
    if(write) {
        if(valid) {
            memcpy(record,message+18,bytes);
            /* Table 12 aliases the final 16 bytes of the configuration. */
            if(table==12) memmove(s->editable+CONFIG_SIZE-16,record,16);
            persist_table(s,table,page,base[table]+(table==9?128*page:0));
        }
        unsigned result=valid?0:255;
        if(s->router->module==6) result=valid?2:1;
        else if(valid) t->dirty=1;
        uint8_t m[18]={0,43,0,3,2,0,84,17,6,0,result,valid?255:10};
        memcpy(m+12,h+2,4);
        serial_crc(t,m,16);
    } else {
        uint8_t m[3262]={0,43,0,3,2,0,85,17,0,0,valid?0:255,valid?255:14};
        put16(m+8,bytes+10);
        memcpy(m+12,h,8);
        if(valid) memcpy(m+20,record,bytes);
        unsigned crc=packet_crc(m,20+bytes);
        m[20+bytes]=crc>>8; m[21+bytes]=crc;
        t->serial(m,22+bytes);
    }
    return 1;
}

/* 0x76e3c. The input is a 44-byte wave header followed by sample bytes.
 * The 8 kHz branch zero-extends each byte, without interpolation. */
static int sample_upload(Session *s,const uint8_t *p,unsigned n)
{
    Router *r=s->router;
    ParameterRecords *t=s->records;
    if(r->secondary_status!=1 && r->secondary_status!=6) return 1;
    if(n<48) return 0;
    unsigned index=get16(p),size=get16(p+2),rate=get16(p+32)+65536u*get16(p+34);
    if(!index || index>54 || size<44 || size>n-4) return 0;
    if(rate!=8000 && rate!=16000) return 0;
    unsigned bytes=(size-44)*(rate==8000?2:1);
    if(bytes && (!t->samples || t->capacity<bytes)) return 0;
    r->secondary_status=6; t->dirty=1;
    if(index==1) {
        int status=s->store?nv_read(s->store,817,t->catalog,436):
            (int)r->service(0x84158,817,436,0x41b750,0);
        if(status) for(unsigned i=0;i<54;i++) {
            memset(t->catalog+i*8,0,4); put16(t->catalog+i*8+6,0);
        }
    }
    unsigned result=bytes?0:2;
    if(rate==8000) {
        for(unsigned i=0;i<bytes/2;i++) put16(t->samples+2*i,p[48+i]);
    } else if(bytes) memcpy(t->samples,p+48,bytes);
    for(unsigned off=0;off<bytes && off<100000;off+=20000) {
        unsigned key=813+index*5+off/20000;
        unsigned chunk=bytes-off>20000?20000:bytes-off;
        if(s->store) result|=nv_write(s->store,key,t->samples+off,chunk);
        else result|=r->service(0x841cc,key,chunk,off,1);
    }
    if(bytes) r->service(0xa0a6c,0,0,0,0);
    if(bytes>120000) result=3;
    if(!result) {
        uint8_t *e=t->catalog+8*(index-1);
        put16(e,index); put16(e+2,2); put16(e+6,bytes);
    }
    uint8_t reply[]={0,38,0,35,2,0,248,17,4,0,index,0,result,0,255,255};
    t->serial(reply,sizeof reply);
    return 1;
}

/* 0x79308. The destination depends on the secondary worker's mode. */
static int report_measurement(Session *s,const uint8_t *p,unsigned n)
{
    if(n<10) return 0;
    ParameterRecords *t=s->records;
    unsigned mode=s->router->secondary_status;
    uint8_t m[22]={0,37,0,36,2,0,134,17,10};
    memcpy(m+10,p,10); m[20]=m[21]=255;
    if(mode==4) {
        if(!s->post) return 0;
        m[1]=4; m[3]=3; s->post(m,22);
    } else if(t->active_b==1) {
        s->router->service(0x7e400,get16(p+8),get16(p+6),0,0);
        s->router->service(0xa0a6c,0,0,0,0);
    } else {
        if(mode==2) { m[1]=41; m[3]=3; m[6]=2; m[7]=18; }
        /* 0x7952c jumps past the endpoint and ID stores in other modes.
         * Never propagate allocator contents through the serial callback. */
        else if(mode!=3) { memset(m,0,4); m[6]=m[7]=0; }
        t->serial(m,22);
    }
    return 1;
}

static int enter_bank(Session *s,const uint8_t *m,unsigned size)
{
    Router *r=s->router;
    ParameterRecords *t=s->records;
    if(r->secondary_status==4 || r->ready_a!=23) return 1;
    if(size<16) return 0;
    if(s->alternate==1) {
        s->alternate=8; session_reselect(s,s->secondary);
        s->deferred_id=0x11c6; memmove(s->deferred,m,16);
        return 1;
    }
    if(get16(m+14)!=packet_crc(m,14)) return serial_error(t,0x11c6);
    r->secondary_status=2;
    uint8_t reply[16]={0,41,0,3,2,0,199,17,4};
    for(unsigned i=0;i<2 && r->module!=3;i++) if(!memcmp(t->bank[i]+4,m+10,4)) {
        t->selected=i;
        if(r->waiting==1) session_carrier_notice(s,0);
        session_close_output(s);
        r->service(0x768b8,1,0,0,0);
        r->service(0x5aba4,1,0,0,0);
        r->service(PC_RF_UPDATE_FLAGS,238,0,0,0);
        reply[10]=reply[11]=reply[12]=1;
        if(s->codec_mode<4) reply[13]=s->codec_mode==1?18:2;
        break;
    }
    serial_crc(t,reply,14);
    return 1;
}

static int leave_bank(Session *s,unsigned id,const uint8_t *m,unsigned size)
{
    Router *r=s->router;
    int bank=id==0x11cf;
    if(size<18) return 0;
    if(bank && r->secondary_status==3) return 0;
    if(bank && r->secondary_status!=2 && r->secondary_status!=5) return 1;
    if(packet_crc(m,16)!=get16(m+16)) return serial_error(s->records,bank?id:0x1158);
    if(!bank) session_watch_request(s,1);
    unsigned marker=bank?0x0221:0x1220;
    if(get16(m+10)!=marker || get16(m+12)!=marker) return 1;
    if(!bank) r->secondary_status=1;
    unsigned option=get16(m+14);
    if(option==1) {
        r->service(PC_IND_OUTPUT1_200,0,0,0,0);
        if(!s->level) r->service(PC_IND_OUTPUT0_500,1,0,0,0);
        if(bank) r->secondary_status=0;
        r->service(0x5aba4,0,0,0,0);
        r->service(0x769d4,1,0,0,0);
        r->service(PC_RF_UPDATE_FLAGS,238,1,0,0);
        session_resume_watch(s);
    } else if(option==2 || option==3) {
        r->service(0x769d4,1,0,0,0);
        r->service(0x9e4dc,bank && option==3?200:1000,0,0,0);
        r->service(0xa1834,0,0,0,0);
        r->service(0x48694,0,0,0,0);
    }
    return 1;
}

/* The 0x4d260 serial writer consumes complete packets. Keep it separate
 * from the queue callback, whose length can differ from the header. */
int session_serial(Session *s,unsigned id,const uint8_t *message,unsigned size)
{
    if(!s->records || !s->records->serial || !message || size<12) return 0;
    ParameterRecords *t=s->records;
    unsigned index=t->selected!=0;
    uint8_t *bank=t->bank[index];
    const uint8_t *p=message+10;
    unsigned n=size-12,len=2;
    uint8_t m[98]={0,41,0,3,2,0,id+1,(id+1)>>8,2,0,1,0};
    switch(id) {
    case 0x11cc: {
        if(n<4) return 0;
        if(s->router->sleep_flags || get16(p)!=0x2046) return 1;
        unsigned op=get16(p+2);
        unsigned value=op==2?measure_word(s):
            op==3?s->router->service(0x9bf84,0,0,0,0):
            op==4?s->router->service(0x4853c,0,0,0,0):0;
        uint8_t reply[]={0,4,0,3,2,0,205,17,4,0,op,op>>8,value,value>>8,255,255};
        t->serial(reply,16); return 1;
    }
    case 0x1140:
        if(s->router->secondary_status==4 || s->router->ready_a!=23) return 1;
        if(size<34) return 0;
        if(get16(message+32)!=packet_crc(message,32)) return serial_error(t,id);
        if(s->alternate==1) {
            session_watch_request(s,0);
            s->alternate=9; session_reselect(s,s->secondary);
            s->deferred_id=id; memmove(s->deferred,message,34); return 1;
        }
        /* Preserve the original service for the remaining access decision. */
        return 0;
    case 0x665: return report_measurement(s,p,n);
    case 0x11c6: return enter_bank(s,message,size);
    case 0x11cf: case 0x1141: case 0x1158: return leave_bank(s,id,message,size);
    case 0x11f7: return sample_upload(s,p,n);
    case 0x11c8: case 0x11ca: case 0x1220: case 0x122a:
        return transfer_bank(s,id,message,size);
    case 0x1144: case 0x1145: return transfer_table(s,id==0x1144,message,size);
    case 0x1146: case 0x1147:
        if(s->router->secondary_status!=1) return 1;
        if(id==0x1146) {
            if(n<32 || !s->editable || !s->book || s->book->size<CONFIG_SIZE ||
               s->editable!=s->book->config) return 0;
            for(unsigned j=0;j<16;j++) s->editable[8+j]=p[2*j];
            session_save_config(s,503,0,50,1);
        }
        m[1]=38; m[3]=35; m[6]=id==0x1146?83:86; m[8]=id==0x1146?50:2;
        m[10]=0; m[12]=m[13]=255;
        t->serial(m,14); return 1;
    case 0x11d1: {
        unsigned value=measure_word(s);
        if(value==65535) s->router->service(0xa0a6c,0,0,0,0);
        else {
            put16(m+10,value); m[12]=m[13]=255;
            t->serial(m,14);
        }
        return 1;
    }
    case 0x122e: case 0x1232: {
        if(id==0x1232 && n<12) return 0;
        for(unsigned i=0;i<6;i++) {
            if(id==0x122e) memcpy(m+10+2*i,bank+fields[i],2);
            else memcpy(bank+fields[i],p+2*i,2);
        }
        if(id==0x122e) len=12;
        break;
    }
    case 0x1230: case 0x1234: {
        if(n<2) return 0;
        unsigned row=get16(p);
        if(!row || row>13) return 0;
        uint8_t *record=bank+20+(row-1)*84;
        if(id==0x1230) {
            len=86; put16(m+10,row); memcpy(m+12,record,84);
        } else {
            if(n<86) return 0;
            memcpy(record,p+2,84);
            if(row==13) {
                if(index) memcpy(t->bank[0]+8,bank+8,2);
                save_bank(s,0);
                if(index) save_bank(s,1);
            }
        }
        break;
    }
    case 0x1236: {
        unsigned count=get16(bank+1112);
        if(count>20) return 0;
        len=82; memcpy(m+10,bank+1112,2+4*count); break;
    }
    case 0x1238:
        if(n<2 || get16(p)>20 || 2+4*get16(p)>n) return 0;
        memcpy(bank+1112,p,2+4*get16(p));
        m[10]=0; /* allocator residue on stock */
        break;
    default: return 0;
    }
    m[8]=len;
    put16(m+10+len,packet_crc(m,10+len));
    t->serial(m,len+12);
    return 1;
}

/* Type 3 uses a fixed input CRC position for each opcode. Several replies
 * have a declared length or endpoint that differs from their actual layout. */
static int codec_transfer(Session *s,unsigned id,const uint8_t *p,unsigned size)
{
    ParameterRecords *t=s->records;
    uint8_t m[44]={0,42,0,3,3};
    uint8_t *c=s->codec;
    put16(m+6,id+1);
    if(id==0x1176 || id==0x1178) {
        unsigned end=id==0x1176?14:10;
        if(id==0x1178 && size<14) return 0;
        m[1]=3; m[3]=4; m[4]=2; m[8]=end-10;
        for(unsigned j=0;j<2;j++) {
            if(id==0x1176) put16(m+10+2*j,t->signed_level[j]);
            else put16(c+112+2*j,t->signed_level[j]=get16(p+10+2*j));
        }
        if(id==0x1178) s->router->service(0x841cc,819,184,0x425864,1);
        put16(m+end,0xffff);
        t->serial(m,end+2);
        return 1;
    }
    if(id<0x202a || id>0x203c || (id&1)) return 0;
    static const uint8_t crc_offset[]={22,12,20,10,12,10,10,42,10,22};
    unsigned end=crc_offset[(id-0x202a)/2];
    if(size<end+2) return 0;
    if(get16(p+end)!=packet_crc(p,end)) return 1;
    unsigned bytes=2,save=0;
    switch(id) {
    case 0x202a:
        for(unsigned i=0;i<4;i++) c[21+i]=p[10+2*i];
        save=1; break;
    case 0x202c:
        for(unsigned i=0;i<4;i++) put16(m+10+2*i,c[21+i]);
        bytes=12; break;
    case 0x202e: memcpy(c+31,p+10,10); save=1; break;
    case 0x2030: memcpy(m+10,c+31,10); bytes=10; break;
    case 0x2032: memcpy(c+41,p+10,2); save=1; break;
    case 0x2034: memcpy(m+10,c+41,2); break;
    case 0x2036:
        m[14]=c[31]; memcpy(m+15,c+56,3); memcpy(m+18,c+1,24);
        bytes=32; break;
    case 0x2038:
        c[0]=6; c[31]=p[14]; memcpy(c+56,p+15,3); memcpy(c+1,p+18,24);
        m[10]=1; save=1; break;
    case 0x203a:
        /* 0x798cc clears the entire header and fills only payload and CRC. */
        memset(m,0,10); memcpy(m+10,c+43,12); bytes=12; break;
    case 0x203c: memcpy(c+43,p+10,12); m[10]=1; save=1; break;
    }
    if(save) {
        if(id!=0x203c) { t->dirty=1; s->router->secondary_status=5; }
        s->router->service(0x841cc,819,184,0x425864,1);
    }
    if(id!=0x203a) m[8]=id==0x202a?12:bytes;
    serial_crc(t,m,10+bytes);
    return 1;
}

/* Type 10. Keep the 96-byte backing record and both eight-byte fields
 * caller-owned. The write/readback service is never a physical flash write. */
static int module_transfer(Session *s,unsigned id,const uint8_t *p,unsigned size)
{
    ParameterRecords *t=s->records;
    uint8_t m[32]={0,43,0,3,10};
    if(!t->module_output) return 0;
    unsigned reply,end;
    if(id==0x2afd) {
        if(size<14) return 0;
        reply=get16(p+12);
        if(reply!=0x2af9 && reply!=0x2afb) return 1;
    } else if(id==0x2af8) reply=0x2af9;
    else if(id==0x2afa) {
        if(size<70) return 0;
        if(packet_crc(p,68)!=get16(p+68)) reply=0x2afc;
        else {
            if(!t->roundtrip) return 0;
            memcpy(t->module_record,p+10,8);
            uint8_t copy[96];
            unsigned attempt=0;
            do {
                memset(copy,0,sizeof copy);
                t->roundtrip(t->module_record,copy);
                s->router->service(0x9addc,0,0,0,0);
                if(!memcmp(copy,t->module_record,96)) break;
                if(++attempt==16) return -1;
            } while(1);
            s->router->service(0x3effc,0x4224ec,0,0,0);
            s->router->service(0x5f33c,0,0,0,0);
            reply=0x2afb;
        }
    } else return 0;
    put16(m+6,reply);
    if(reply==0x2af9) { end=30; memcpy(m+12,t->module_fields,16); }
    else if(reply==0x2afb) { end=12; m[10]=1; }
    else { end=14; put16(m+12,id); }
    m[8]=end-10;
    put16(m+end,packet_crc(m,end));
    t->module_output(m,end+2);
    if(id==0x2afa && reply==0x2afb) {
        s->router->service(0x9766c,100,0,0,0);
        s->router->service(0x3ed04,0,0,0,0);
    }
    return 1;
}

int session_auxiliary(Session *s,unsigned type,unsigned id,const uint8_t *p,unsigned size)
{
    if(!s || !s->router || !s->records || !p || size<10 || get16(p+4)!=type || get16(p+6)!=id) return 0;
    if(type==3 && s->records->serial) return codec_transfer(s,id,p,size);
    if(type==10) return module_transfer(s,id,p,size);
    return 0;
}

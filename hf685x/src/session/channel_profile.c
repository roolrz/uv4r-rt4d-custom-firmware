#include "channel_profile.h"
#include <string.h>

static int half(const uint8_t *p) { return p[0]+256*p[1]; }
static uint32_t word(const uint8_t *p) { return half(p)+65536u*half(p+2); }
static void put(uint8_t *p,unsigned v) { p[0]=v; p[1]=v>>8; }
enum { STRIDE=84, AXIS=1112, MAX_POINTS=13 };
typedef struct {
    const uint8_t *left,*right;
    int distance,width,side;
} Segment;

/* Below/above the table, extrapolate from the nearest end. The firmware
 * truncates frequency differences to kHz before fixed-point operations. */
static int bracket(Segment *s,const uint8_t *table,unsigned count,unsigned offset,
                   unsigned stride,uint32_t f)
{
    unsigned i=0;
    while(i+2<count && f>=word(table+offset+(i+1)*stride)) i++;
    s->left=table+i*STRIDE;
    s->right=s->left+STRIDE;
    uint32_t a=word(table+offset+i*stride),b=word(table+offset+(i+1)*stride);
    if (b<=a) return 0;
    s->width=(b-a)/1000;
    if (f<a) { s->distance=(a-f)/1000; s->side=-1; }
    else if (f>=b && offset!=AXIS+2) { s->distance=(f-b)/1000; s->side=1; }
    else { s->distance=(f-a)/1000; s->side=0; }
    return s->width!=0;
}

static unsigned interpolate(Segment *s,int a,int b,int clamp)
{
    int32_t product=(int32_t)((uint32_t)(b-a)*(uint32_t)s->distance);
    int delta=product/s->width;
    uint32_t result=s->side>0 ? (uint32_t)b : (uint32_t)a;
    result+=s->side<0 ? 0u-(uint32_t)delta : (uint32_t)delta;
    int16_t v=(int16_t)result;
    if (!clamp) return (uint16_t)v;
    return v<0 ? 0 : v>1023 ? 1023 : v;
}
static unsigned ramp(Segment *s,unsigned offset,int pos,int scale,int clamp)
{
    int a=half(s->left+offset), b=half(s->right+offset);
    a+=(half(s->left+offset+2)-a)*pos/scale;
    b+=(half(s->right+offset+2)-b)*pos/scale;
    return interpolate(s,a,b,clamp);
}
static unsigned scalar(Segment *s,unsigned offset)
{
    return interpolate(s,half(s->left+offset),half(s->right+offset),s->side!=0);
}

/* 0x73620. The active channel chooses the band and receive group. The
 * requested index supplies the two frequencies and special-mode override. */
int apply_profile(ChannelProfile *p,const Codeplug *book,unsigned active,unsigned index,unsigned reverse)
{
    if (!p || !book || !book->config || book->size<CONFIG_SIZE ||
        active>=256 || index>=256) return 0;
    uint8_t *out=p->bytes;
    memset(out,0,76);
    if (!receive_group(book,active,p->group,&p->group_count)) return 0;
    BandList band=channel_query(book,active,4)>=300000000 ? p->upper : p->lower;
    const uint8_t *b=band.data;
    if (!b || band.size<=AXIS) return 0;
    unsigned n=half(b+18),m=b[AXIS];
    unsigned mode=channel_query(book,index,CHANNEL_MODE);
    if (n<2 || n>MAX_POINTS || m<2 || m>MAX_POINTS || band.size<AXIS+2+4*m || !mode) return 0;
    unsigned rx=channel_query(book,index,4);
    unsigned tx=reverse==1 ? rx : channel_query(book,index,3);
    unsigned start=half(b+10),step=(uint16_t)(half(b+12)-start)/4;
    for(unsigned i=0;i<5;i++) put(out+64+i*2,start+i*step);
    out[14]=out[24]=0x89;
    int special=channel_query(book,index,5)==3 && mode==2;
    Segment s;
    if (!bracket(&s,b,m,AXIS+2,4,rx)) return 0;
    unsigned base=!special && channel_query(book,active,CHANNEL_MODE)==2 ? 58 : 90;
    for(int i=0;i<9;i++) {
        for(int j=0;j<2;j++) {
            int offset=base+2*j;
            int a=half(s.left+offset+4),c=half(s.right+offset+4);
            a+=(half(s.left+offset)-a)*(8-i)/8;
            c+=(half(s.right+offset)-c)*(8-i)/8;
            out[15+10*j+i]=interpolate(&s,a,c,1);
        }
    }
    if (!bracket(&s,b,n,24,STRIDE,rx)) return 0;
    put(out+4,scalar(&s,56));
    for(int i=0;i<5;i++) put(out+54+i*2,ramp(&s,special ? 98 : 66,i,4,s.side!=0));
    if (!bracket(&s,b,n,20,STRIDE,tx)) return 0;
    put(out,scalar(&s,28));
    put(out+2,scalar(&s,30));
    put(out+74,scalar(&s,102));
    for(unsigned i=special ? 2 : 0;i<4;i++) {
        unsigned offset=(special ? 66 : 32)+2*i;
        unsigned value=s.side ? (unsigned)half((s.side>0 ? s.right : s.left)+offset) : scalar(&s,offset);
        put(out+6+2*i,value);
    }
    return 1;
}

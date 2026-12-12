/* Compose queue producers with AT consumers. Keep APP and AT lengths distinct. */
#include "events.h"
#include "session.h"
#include "receive.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned mode,expected,frames,released,discarded;
static Controller controller;
static unsigned query(unsigned selector)
{
    assert(selector==1);
    return mode;
}
static void send_frame(const uint8_t *frame,unsigned size)
{
    assert(size==9 && frame[0]==0x68 && frame[1]==6 && frame[2]==2);
    assert(frame[3]==expected && !frame[6] && !frame[7] && frame[8]==16);
    assert(!frame_checksum(frame,size));
    frames++;
}
static void lifecycle(uintptr_t fn,uintptr_t p,uintptr_t unused)
{
    assert(fn==RELEASE_PACKET && p && !unused);
    released++;
}
static uint32_t service(uint32_t fn,uint32_t a,uint32_t b,uint32_t c,uint32_t d)
{
    (void)a; (void)b; (void)c; (void)d;
    if(fn==0x65ed8) { assert(a==1); return 0; }
    assert(fn==DISCARD_MESSAGE);
    discarded++;
    return 0;
}
static void post(const uint8_t *m,unsigned n)
{
    uint8_t copy[23];
    unsigned id=m[6]+256u*m[7];
    assert(n<=sizeof copy && n==12u+m[8] && m[n-1]==255 && m[n-2]==255);
    assert(n==(id==0x1016?(mode==1?23u:16u):12u));
    memcpy(copy,m,n);
    EventState at={.controller=&controller,.query_mode=query,.send=send_frame,.call=lifecycle};
    unsigned before=frames;
    assert(route_event(&at,id,copy,n));
    assert(frames==before+1 && released==frames);
}
int main(void)
{
    static uint8_t config[CONFIG_SIZE];
    Codeplug book={.config=config,.size=sizeof config};
    Router r={.service=service};
    Session s={.router=&r,.state=1,.book=&book,.post=post};
    r.session=&s;
    for(mode=1;mode<=2;mode++) {
        uint8_t p[26]={0,3,0,4,1,0,mode==1,16,mode==1?14:0};
        r.message=p; r.available=p[8]+12;
        p[r.available-2]=p[r.available-1]=255;
        expected=109;
        route_worker(&r,SP,0x1000+p[6],0x500000,1,0x1000+p[6],r.available);
        for(unsigned i=0;i<5;i++) {
            expected=(unsigned[]){109,109,121,112,113}[i];
            session_call_result(&s,(unsigned[]){0,1,3,112,113}[i],mode==1);
        }
    }
    for(unsigned i=0;i<4;i++) {
        controller.active_call=1;
        expected=(unsigned[]){98,111,115,116}[i];
        session_empty_notice(&s,(unsigned[]){1,2,115,116}[i],0x1014);
        assert(!controller.active_call);
    }
    expected=124;
    session_empty_notice(&s,2,0x136c);
    assert(discarded==2 && frames==17 && released==17);
    puts("SP call and release -> 17 AT replies, lengths, checksums and queue ownership OK");
}

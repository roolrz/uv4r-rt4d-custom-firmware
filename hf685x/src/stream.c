/* UART stream reassembly. Internal ABI only, with the two scratch buffers
 * configured by the application and chunks supplied by the 1024-byte ring. */
#include "at/frame_format.h"
#include <stdint.h>

#define RAM(T,addr) (*(T volatile *)(addr))
#define MODE RAM(uint8_t,0x423978)
#define EXPECT RAM(uint16_t,0x42354e)
#define USED RAM(uint16_t,0x422d4c)
#define FIRST_TICK RAM(uint32_t,0x417998)
#define PENDING RAM(uint16_t,0x4179a0)
#define GATED RAM(uint8_t,0x4179a2)
#define BLOCK RAM(uint8_t *,0x4179a4)
#define BUFFER RAM(uint8_t *,0x41799c)
enum { WRAPPED = 1, STANDARD = 2, LIMIT = 5120 };
extern int serial_debug(unsigned);
extern void frame_log(const char *, ...);
extern void frame_copy(void *,const void *,unsigned);
extern uint32_t get_ticks(void);
extern void serial_close(void);
extern void standard_ready(uint8_t *,unsigned);
extern void wrapped_ready(uint8_t *,unsigned);

void stream_reset(void)
{
    MODE = 0;
    EXPECT = USED = 0;
    FIRST_TICK = 0;
    RAM(uint16_t,0x423550) = 0;
}

static uint16_t standard_length(const uint8_t *p)
{
    return AT_FRAME_OVERHEAD + (p[6]<<8) + p[7];
}

static void deliver(uint8_t *p, unsigned n)
{
    if (++PENDING >= AT_PENDING_LIMIT) GATED = 1;
    standard_ready(p,n);
}

static void standard_frames(void)
{
    if (USED >= AT_HEADER_BYTES && !EXPECT)
        EXPECT = standard_length(BUFFER);
    if (EXPECT > AT_RX_FRAME_LIMIT) {
        stream_reset();
        return;
    }
    if (!EXPECT || USED < EXPECT) return;
    if (USED == EXPECT) {
        if (BUFFER[EXPECT-1] != AT_FRAME_END) return;
        deliver(BUFFER,EXPECT);
    } else {
        for (unsigned i=0; i<USED;) {
            uint8_t *frame = BUFFER+i;
            if (frame[0] == AT_FRAME_START) {
                if (USED-i < AT_HEADER_BYTES) break;
                EXPECT = standard_length(frame);
                if (EXPECT > AT_RX_FRAME_LIMIT || !EXPECT || EXPECT > USED-i) break;
                if (frame[EXPECT-1] == AT_FRAME_END) {
                    deliver(frame,EXPECT);
                    i += EXPECT;
                    continue;
                }
            }
            i++;
        }
    }
    stream_reset();
}

void serial_parse(uint8_t *data, unsigned n)
{
    if (!n) return;
    if (serial_debug(0)) {
        frame_log((const char *)0xd2804,n,EXPECT,USED);
        for (unsigned i=0; i<n; i++)
            frame_log((const char *)0xd2814,data[i]);
        frame_log((const char *)0x159d1d);
    }
    if (RAM(uint8_t,0x411bf6)==1 && RAM(uint8_t,0x42597c) && !RAM(uint8_t,0x42dcfc)) {
        serial_close();
        return;
    }
    if (USED && MODE==STANDARD && get_ticks()-FIRST_TICK>AT_RX_TIMEOUT_TICKS)
        stream_reset();
    if (n>(unsigned)LIMIT-USED) {
        stream_reset();
        return;
    }
    if (!USED && !(n>=2 && data[0]==WRAP_MARKER && data[1]==WRAP_MARKER)) {
        unsigned i = 0;
        while (i<n && data[i]!=AT_FRAME_START) i++;
        if (i<n) { data+=i; n-=i; }
    }
    frame_copy(BLOCK,data,n);
    if (!USED) {
        uint8_t *p = BLOCK;
        if (p[0]==WRAP_MARKER && p[1]==WRAP_MARKER) {
            MODE = WRAPPED;
            EXPECT = WRAP_OVERHEAD + p[2] + (p[3]<<8);
        } else if (p[0]==AT_FRAME_START && GATED!=1) {
            MODE = STANDARD;
            FIRST_TICK = get_ticks();
            EXPECT = n>=AT_HEADER_BYTES ? standard_length(p) : 0;
            if (EXPECT>AT_RX_FRAME_LIMIT) {
                stream_reset();
                return;
            }
        } else return;
    }
    if (!MODE) return;
    frame_copy(BUFFER+USED,BLOCK,n);
    USED += n;
    if (MODE==STANDARD) {
        standard_frames();
    } else if (MODE==WRAPPED && USED>=EXPECT) {
        unsigned length = EXPECT;
        if (length>=2 && BUFFER[length-2]==WRAP_END_FIRST && BUFFER[length-1]==WRAP_END_LAST)
            wrapped_ready(BUFFER,length);
        else if (USED==length)
            return;
        stream_reset();
    }
}

extern void *frame_alloc(unsigned);
extern void *find_device(const char *);
extern void serial_read(void *,unsigned);
extern int set_rx_callback(void *,void (*)(void *,unsigned));
extern int queue_post(unsigned,void *,unsigned,void *);
extern void alloc_failure(const char *,const char *,unsigned);

int stream_init(void)
{
    BUFFER = frame_alloc(LIMIT);
    BLOCK = frame_alloc(1024);
    return set_rx_callback(find_device((const char *)0xd281a),serial_read);
}

/* The 16-bit counter is outstanding work, decremented by the type-zero
 * dispatcher. Do not undo increments on failed enqueue in the model. */
void standard_ready(uint8_t *p, unsigned n)
{
    uint8_t *packet = frame_alloc(n);
    if (!packet) {
        alloc_failure((const char *)0xd1947,(const char *)0xd2487,0x477);
        for (;;) {}
    }
    frame_copy(packet,p,n);
    queue_post(0,packet,n,RAM(void *,0x42eb14));
}

void serial_close(void)
{
    uint16_t *msg = frame_alloc(14);
    if (!msg) {
        alloc_failure((const char *)0xd1947,(const char *)0xd2820,145);
        for (;;) {}
    }
    msg[0]=QUEUE_ENDPOINT_SP; msg[1]=QUEUE_ENDPOINT_AT;
    msg[2]=QUEUE_TYPE_REQUEST; msg[3]=MSG_SERIAL_CLOSE;
    msg[4]=2; msg[5]=0; msg[6]=0xffff;
    queue_post(MSG_SERIAL_CLOSE,msg,14,RAM(void *,0x42eb14));
}

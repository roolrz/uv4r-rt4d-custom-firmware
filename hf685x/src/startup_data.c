/* Application service initialization after the scheduler starts.
 * Offsets passed to read_flash are physical module offsets. The original
 * comparison routine and storage writes remain external to this port. */
#include <stdint.h>

enum { RECORD_BYTES=96, FIELD_BYTES=8, PAGE_BYTES=256 };
#define PRODUCT ((uint8_t *)0x411c28)
#define CHECKED (*(volatile uint8_t *)0x411c30)
#define REFERENCE ((uint8_t *)0x411c31)
#define RECORD ((uint8_t *)0x4224ec)
#define RECORD_NAME ((const char *)0xd2417)

extern int read_flash(void *,unsigned,unsigned);
extern void frame_fill(void *,int,unsigned);
extern void frame_copy(void *,const void *,unsigned);
extern void *frame_alloc(unsigned);
extern unsigned read_setting(const char *,void *,unsigned,unsigned *);
extern int save_record(const void *);
extern void check_record(const void *,void *,const void *);
extern int record_status(void);
extern void report_unavailable(void);
extern void copy_product(void *,const void *,unsigned);
extern unsigned packet_sum(const void *,unsigned);
extern void prepare_output(void *,unsigned,int);
extern void serial_send(uint8_t *,unsigned);

void load_reference(void *dst) { read_flash(dst,FIELD_BYTES,0x10024); }
void load_candidate(void *dst) { read_flash(dst,FIELD_BYTES,0x10048); }

int find_record(void)
{
    uint8_t page[PAGE_BYTES];
    for (unsigned at=0x10f00;at>0x10000;at-=PAGE_BYTES) {
        frame_fill(page,255,sizeof page);
        read_flash(page,sizeof page,at);
        /* A non-erased byte anywhere in the page selects its prefix. */
        for (unsigned i=0;i<sizeof page;i++) {
            if (page[i]!=255) {
                frame_copy(RECORD,page,RECORD_BYTES);
                return 1;
            }
        }
    }
    return 0;
}

void send_service_frame(uint8_t *data,unsigned length)
{
    if (!record_status()) prepare_output(data,length,1);
    serial_send(data,length);
}

void unavailable_frame(void)
{
    uint8_t *frame=frame_alloc(12);
    if (!frame) return;
    frame_fill(frame,0,12);
    frame[1]=0x2b;
    frame[3]=3;
    frame[4]=10;
    frame[6]=0xfe;
    frame[7]=0x2a;
    unsigned sum=packet_sum(frame,10);
    frame[10]=sum;
    frame[11]=sum>>8;
    send_service_frame(frame,12);
}

void read_record(void *dst)
{
    unsigned actual=0;
    read_setting(RECORD_NAME,dst,RECORD_BYTES,&actual);
    if (!actual) frame_fill(dst,0,RECORD_BYTES);
}

int init_3f1c8(void)
{
    if (!CHECKED) {
        uint8_t candidate[FIELD_BYTES]={0};
        copy_product(PRODUCT,(const void *)0xd2411,FIELD_BYTES);
        load_reference(REFERENCE);
        load_candidate(candidate);
        check_record(PRODUCT,candidate,REFERENCE);
        if (!record_status()) {
            read_record(RECORD);
            frame_copy(candidate,RECORD,FIELD_BYTES);
            check_record(PRODUCT,candidate,REFERENCE);
        }
        if (!record_status() && find_record()==1) {
            frame_copy(candidate,RECORD,FIELD_BYTES);
            check_record(PRODUCT,candidate,REFERENCE);
            if (record_status()==1) save_record(RECORD);
        }
        if (!record_status()) {
            report_unavailable();
            unavailable_frame();
        }
        CHECKED=1;
    }
    return record_status();
}

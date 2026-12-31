#include "packet.h"
#include "packet_store.h"
#include "power_store.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_mdc(void)
{
    /* Independent 01 80 12 34 2E 3E 00 PTT ID with seven parity bytes.
     * Check on-air bit order as well as every possible one-symbol error. */
    static const uint8_t air[] = {
        0xff,0xff,0xff,0xfb,0x72,0x40,0x99,0xa7,0xb6,0x21,0xc0,0xc6,
        0xfa,0x2a,0x4c,0xf9,0xff,0xed,0xeb,0x0c,0xc5,0x33
    };
    uint8_t data[MDC_BYTES];
    uint16_t id;
    mdc_encode(data,0x1234);
    assert(!memcmp(air,data,sizeof air));
    for (unsigned i=0; i<112; ++i) {
        memcpy(data,air+8,MDC_DATA);
        data[i/8] ^= 1u<<(i%8);
        assert(mdc_decode(data,&id) && id==0x1234);
        for (unsigned n=0; n<MDC_DATA; ++n) data[n]^=255;
        assert(mdc_decode(data,&id) && id==0x1234);
    }
    memset(data,0,sizeof data);
    assert(!mdc_decode(data,&id));
    for (unsigned i=1; i<65536; i+=97) {
        mdc_encode(data,i);
        assert(mdc_decode(data+8,&id) && id==i);
    }
}

static unsigned receive(const PacketBits *b, bool inverted, PacketReport *r)
{
    AprsDecoder rx={0};
    unsigned frames=0;
    for (unsigned i=0; i<b->bits; ++i) {
        bool tone=b->bytes[i/8] & (128u>>(i%8));
        frames += aprs_receive(&rx,tone!=inverted,r);
    }
    return frames;
}

static void test_power(void)
{
    uint8_t data[POWER_SIZE];
    PowerStore s;
    memset(data, 0xff, sizeof data);
    assert(power_decode(&s,data) && s.next==POWER_LOG && !power_choice(&s,0));
    memcpy(data, "UV4P", 4);
    data[4]=1;
    data[5]=FM_POWER_ULTRA_LOW;
    memset(data+6,0,POWER_MAP_BYTES);
    data[6]=0x34;
    data[517]=0x20;
    unsigned crc=packet_crc(data,518,0xffff);
    data[518]=crc;
    data[519]=crc>>8;
    assert(power_decode(&s,data) && s.user==FM_POWER_ULTRA_LOW);
    assert(power_choice(&s,0)==POWER_FOLLOW && power_choice(&s,1)==3 && power_choice(&s,1023)==2);
    power_entry(data+POWER_LOG,1023,true,FM_POWER_HIGH);
    power_entry(data+POWER_LOG+4,1,false,FM_POWER_LOW);
    assert(power_decode(&s,data) && s.next==POWER_LOG+8 && s.user==FM_POWER_HIGH);
    assert(power_choice(&s,1023)==POWER_FOLLOW && power_choice(&s,1)==1);
    power_entry(data+POWER_LOG+8,POWER_USER_ONLY,true,FM_POWER_ULTRA_LOW);
    assert(power_decode(&s,data) && s.user==FM_POWER_ULTRA_LOW && power_choice(&s,1)==1);
    data[POWER_LOG+4]^=1;
    assert(!power_decode(&s,data) && s.next==POWER_SIZE);
    data[POWER_LOG+4]^=1;
    for (unsigned i=POWER_LOG;i<POWER_SIZE;i+=4) power_entry(data+i,0,true,FM_POWER_LOW);
    assert(power_decode(&s,data) && s.next==POWER_SIZE);
    data[6]^=1;
    assert(!power_decode(&s,data) && !power_choice(&s,0));
}

int main(void)
{
    test_power();
    uint8_t mode_data[MODES_SIZE];
    memset(mode_data,255,sizeof mode_data);
    PacketModes modes;
    MdcMap legacy={.bits={1}};
    assert(packet_modes_decode(&modes,mode_data) && packet_mode(&modes,&legacy,0)==MDC_ID);
    memcpy(mode_data,"UV4A",4);
    mode_data[4]=1;
    memset(mode_data+6,0,MODES_BYTES);
    mode_data[6]=0x43;
    mode_data[517]=0x50;
    unsigned sum=packet_crc(mode_data,518,0xffff);
    mode_data[518]=sum;
    mode_data[519]=sum>>8;
    assert(packet_modes_decode(&modes,mode_data));
    assert(packet_mode(&modes,&legacy,0)==APRS_POSITION && packet_mode(&modes,&legacy,1)==APRS_MESSAGE);
    assert(packet_mode(&modes,&legacy,1023)==APRS_LISTEN);
    packet_mode_record(mode_data+MODES_LOG,1023,PACKET_OFF);
    assert(packet_modes_decode(&modes,mode_data) && packet_mode(&modes,&legacy,1023)==PACKET_OFF);
    mode_data[MODES_LOG]^=1;
    assert(!packet_modes_decode(&modes,mode_data));
    test_mdc();
    MdcMap map;
    uint8_t record[MDC_STORE_SIZE] = {'U','V','4','M',1,255,0x81,1,[133]=0x80};
    uint16_t crc = packet_crc(record,134,0xffff);
    record[134] = crc;
    record[135] = crc >> 8;
    assert(MDC_STORE_ADDRESS == 0x2ef8 && mdc_map_decode(&map,record));
    for (unsigned i=0; i<=1024; ++i)
        assert(mdc_map_enabled(&map,i) == (i==0 || i==7 || i==8 || i==1023));
    record[6] ^= 2;
    assert(!mdc_map_decode(&map,record) && !mdc_map_enabled(&map,0));
    PacketConfig saved={0};
    uint8_t blob[PACKET_STORE_SIZE]={'U','V','4','X',1,255,0x34,0x12};
    memcpy(blob+8,"TEST-5",6);
    uint16_t checksum=packet_crc(blob,126,0xffff);
    blob[126]=checksum;
    blob[127]=checksum>>8;
    assert(packet_store_decode(&saved,blob) && saved.mode==PACKET_OFF &&
           saved.id==0x1234 && !strcmp(saved.call,"TEST-5"));
    blob[6]^=1;
    assert(!packet_store_decode(&saved,blob) && saved.id==0x1234);
    assert(packet_crc((const uint8_t *)"123456789",9,0xffff)==0x906e);
    PacketConfig c={.mode=APRS_POSITION,.call="N0CALL-15",.target="TEST-7",
                    .position="3112.00N/12130.00E-",.text="Hello world!"};
    PacketBits b;
    PacketReport r;
    assert(aprs_encode(&c,&b));
    assert(receive(&b,false,&r)==1 && r.kind==APRS_POSITION);
    assert(!strcmp(r.from,c.call) && !strcmp(r.text,c.position));
    assert(receive(&b,true,&r)==1);
    b.bytes[41]^=4;
    assert(!receive(&b,false,&r));
    c.mode=APRS_MESSAGE;
    assert(aprs_encode(&c,&b) && receive(&b,false,&r)==1);
    assert(r.kind==APRS_MESSAGE && !strcmp(r.to,c.target) && !strcmp(r.text,c.text));
    memset(c.text,'?',APRS_TEXT);
    assert(aprs_encode(&c,&b) && receive(&b,true,&r)==1 && !strcmp(r.text,c.text));
    assert(!aprs_call("TOOLONG") && !aprs_call("N0CALL-16") && !aprs_call("-1"));
    assert(!aprs_position("3160.00N/12130.00E-") && !aprs_position("9000.01S/18000.00W-"));
    assert(aprs_position("9000.00S/18000.00W-"));
    assert(!aprs_message("test{1") && !aprs_message(""));
    uint8_t path[PATH_SIZE]={'U','V','4','D',1,255};
    memset(path+26,255,4);
    memcpy(path+6,"WIDE1-1",7);
    memcpy(path+16,"WIDE2-1",7);
    sum=packet_crc(path,30,0xffff);
    path[30]=sum;
    path[31]=sum>>8;
    assert(packet_path_decode(&c,path) && !strcmp(c.via[1],"WIDE2-1"));
    assert(aprs_encode(&c,&b) && receive(&b,false,&r)==1 && !strcmp(r.text,c.text));
    uint8_t ui[APRS_UI_MAX];
    assert(aprs_ui(&c,ui)==108 && ui[28]==3 && ui[29]==0xf0);
    assert(!memcmp(ui+41,c.text,APRS_TEXT));
    c.mode=APRS_LISTEN;
    assert(aprs_ui(&c,ui)==0);
    c.mode=APRS_MESSAGE;
    path[8]^=1;
    assert(!packet_path_decode(&c,path));
    c.via[0][0]=0;
    assert(!aprs_encode(&c,&b));
    c.call[0]=0;
    assert(!aprs_encode(&c,&b) && !b.bits);
    /* Verify CRC-valid non-uncompressed APRS UI frames (status '>' and Mic-E '`') decode cleanly. */
    {
        uint8_t status_frame[64] = {
            'A'<<1,'P'<<1,'R'<<1,'S'<<1,' '<<1,' '<<1,0xe0,
            'B'<<1,'A'<<1,'4'<<1,'L'<<1,'W'<<1,'Q'<<1,0x61|(7<<1),
            0x03,0xf0,'>','O','n',' ','a','i','r'
        };
        unsigned len = 23;
        uint16_t fcs = packet_crc(status_frame, len, 0xffff);
        status_frame[len++] = (uint8_t)fcs;
        status_frame[len++] = (uint8_t)(fcs >> 8);
        AprsDecoder rx = {0};
        bool tone = false;
        unsigned ones = 0, got = 0;
        for (unsigned f = 0; f < 4; ++f) {
            for (unsigned k = 0; k < 8; ++k) {
                tone ^= !((0x7eu >> k) & 1u);
                got += aprs_receive(&rx, tone, &r);
            }
        }
        for (unsigned i = 0; i < len * 8u; ++i) {
            unsigned bit = (status_frame[i / 8u] >> (i % 8u)) & 1u;
            tone ^= !bit;
            got += aprs_receive(&rx, tone, &r);
            ones = bit ? ones + 1u : 0u;
            if (ones == 5u) {
                tone ^= 1u;
                got += aprs_receive(&rx, tone, &r);
                ones = 0;
            }
        }
        for (unsigned k = 0; k < 8; ++k) {
            tone ^= !((0x7eu >> k) & 1u);
            got += aprs_receive(&rx, tone, &r);
        }
        assert(got == 1 && r.kind == APRS_LISTEN && !strcmp(r.from, "BA4LWQ-7") && !strcmp(r.text, ">On air"));
    }
    /* Verify Mic-E frame decoding (real Yaesu over-the-air frame layout). */
    {
        uint8_t mice[64] = {
            'S'<<1,'Q'<<1,'P'<<1,'V'<<1,'Z'<<1,'L'<<1,0xe0,
            'B'<<1,'I'<<1,'4'<<1,'B'<<1,'H'<<1,'G'<<1,0x61|(1<<1),
            0x03,0xf0,'`','1','>',0x1c,'l',' ',0x1c,'R','/','`',
            'S','h','a','n','g','h','a','i'
        };
        unsigned len = 34;
        uint16_t fcs = packet_crc(mice, len, 0xffff);
        mice[len++] = (uint8_t)fcs;
        mice[len++] = (uint8_t)(fcs >> 8);
        AprsDecoder rx = {0};
        bool tone = false;
        unsigned ones = 0, got = 0;
        for (unsigned f = 0; f < 4; ++f) {
            for (unsigned k = 0; k < 8; ++k) {
                tone ^= !((0x7eu >> k) & 1u);
                got += aprs_receive(&rx, tone, &r);
            }
        }
        for (unsigned i = 0; i < len * 8u; ++i) {
            unsigned bit = (mice[i / 8u] >> (i % 8u)) & 1u;
            tone ^= !bit;
            got += aprs_receive(&rx, tone, &r);
            ones = bit ? ones + 1u : 0u;
            if (ones == 5u) {
                tone ^= 1u;
                got += aprs_receive(&rx, tone, &r);
                ones = 0;
            }
        }
        for (unsigned k = 0; k < 8; ++k) {
            tone ^= !((0x7eu >> k) & 1u);
            got += aprs_receive(&rx, tone, &r);
        }
        assert(got == 1 && r.kind == APRS_POSITION && !strcmp(r.from, "BI4BHG-1") &&
               !strcmp(r.text, "3106.  N/12134.00ER Shanghai"));
    }
    puts("MDC1200 PTT ID, single-symbol correction, AX.25 FCS, HDLC and APRS position/message OK");
}

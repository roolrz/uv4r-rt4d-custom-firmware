#include "board.h"
#include "codeplug.h"
#include "dmr.h"
#include "fm.h"
#include "hf_trace.h"
#include "hf_transfer.h"
#include "keypad.h"
#include "lcd.h"
#include "sms.h"
#include "ui.h"
#include "packet_store.h"
#include "power_store.h"
#include "resume.h"
static uint8_t resume_record[RESUME_BYTES] = {
    'C','H','1',2,1,0,0,0,0xff,0xff,5,0,ALL_CHANNELS,0
};
static volatile unsigned resume_writes;
static uint8_t power_flash[32];
static uint8_t mode_flash[4]={255,255,255,255};

#include "FreeRTOS.h"
#include "task.h"
#include <string.h>

unsigned int system_core_clock = 16000000u;
static StaticTask_t check_task;
/* The long UI scenario also calls nested checks and saves a FreeRTOS context. */
static StackType_t check_stack[1024];
static uint32_t keys;
static char lines[64][32];
static uint32_t text_pixels[64][4];
static BoardRadioLed led;
static bool font_attached;
static bool supply_voltage;
static uint16_t detector = 2;
static volatile unsigned detector_reads;
static volatile uint16_t radio_irq;
static bool afsk_active;
static volatile bool afsk_done;
static PacketBits sent_bits;
static uint16_t rf[128];
static char large_frequency[17];
static char channel_title[24];
static char power_glyph;
static char status_line[144];
static unsigned status_writes;
static bool cps_active;
static bool swd_pins;
static bool debugger_attached;
static const char *serial_input;
static char serial_output[1024];
static uint32_t serial_losses;
static uint8_t written_channel[STOCK_RECORD_SIZE];
static uint8_t hf_reply[HF6853_FRAME_OVERHEAD + 162];
static size_t reply_at, reply_size;
static bool reply_to_hf;
static bool hf_aprs_build, hf_aprs_reject, hf_aprs_drop;
static bool bk_conflict;
static unsigned bad_bk_reads;
static uint8_t hf_aprs_token[2];
static unsigned hf_aprs_configs, hf_aprs_keys, hf_aprs_cancels;
static unsigned hf_aprs_version=15;
static bool ysf_fixture, ysf_supported, ysf_tx, ysf_deny, ysf_drop_release;
static unsigned ysf_keys, ysf_configs;
static unsigned dv_index, dv_keys, dv_configs;
static const uint8_t dv_commands[] = {0,0xe6,0xf0,0xf5,0xd8};
static const uint8_t multi_version[] = {2,1,0,0,'Y','S','F','4'};
static uint8_t ysf_token[2];
static bool powered;
static volatile BoardBridgeMode bridge;
static volatile unsigned loader_requests;
static volatile uint32_t bridge_host_count;
static volatile BoardBridgePhase bridge_phase;
static bool loader_online;
static bool reject_profile;
static bool drop_next_profile_ack;
static volatile uint32_t hf_losses;
static bool drop_leave_ack;
static bool dmr_audio;
static bool analog_route;
static unsigned power_ons;
static unsigned leave_commands;
static uint32_t hf_frequency_hz;
static uint8_t hf_power;
static unsigned hf_bias_writes;
static bool drop_version_reply;
static unsigned version_requests;
static unsigned flash_writes;
static unsigned battery_samples;
static bool stall_next_frame;
static bool frame_stalled;
static uint8_t draft[SMS_RECORD_SIZE];
static bool flash_locked = true;
static unsigned fault_reads;
static uint32_t fault_address;
enum { STATUS_ICON, LOCK_ICON, SCAN_ICON };
static uint8_t home_icons[3][8];

static void semihost(uint32_t op, const void *arg)
{
    register uint32_t r0 __asm("r0") = op;
    register const void *r1 __asm("r1") = arg;
    __asm volatile("bkpt 0xab" : "+r"(r0) : "r"(r1) : "memory");
}

#define STRINGIFY_(value) #value
#define STRINGIFY(value) STRINGIFY_(value)
#define CHECK(test) do { \
    if (!(test)) { \
        semihost(4, "UI test failed at line " STRINGIFY(__LINE__) ": " #test "\n"); \
        semihost(0x20, (uint32_t[]){0x20026u, 1}); \
        radio_panic(); \
    } \
} while (0)

static void tap(uint32_t button)
{
    keys = button;
    vTaskDelay(55);
    keys = 0;
    vTaskDelay(55);
}

static void stall_display(void)
{
    stall_next_frame = true;
    for (unsigned i = 0; i < 220u && !frame_stalled; ++i) {
        vTaskDelay(1);
    }
    CHECK(frame_stalled);
}

enum { FRONT_GREEN = 0, FRONT_RED = 3, FRONT_FOUR_DOTS = 4, FRONT_NONE };
static unsigned front_contact;
static int front_column = -1;
static unsigned release_after_settles;

static uint8_t front_rows(void)
{
    return front_contact == FRONT_FOUR_DOTS || front_column == (int)front_contact ? 1u : 0u;
}

static void front_drive(unsigned column, bool released)
{
    front_column = released ? -1 : (int)column;
}

static void front_delay(uint32_t us)
{
    (void)us;
    if (release_after_settles && !--release_after_settles)
        front_contact = FRONT_NONE;
}

static void tap_front(unsigned contact)
{
    front_contact = contact;
    tap(keypad_scan((KeypadIo){front_rows, front_drive, front_delay}));
}

static void check_menu_release(void)
{
    const KeypadIo io = {front_rows, front_drive, front_delay};
    /* PF1 opens between the first and last direct-row reads. Exercise
     * every settle interval through task_input and the HOME gesture. */
    for (unsigned step = 1; step <= 8; ++step) {
        front_contact = FRONT_FOUR_DOTS;
        keys = keypad_scan(io);
        vTaskDelay(55);
        release_after_settles = step;
        keys = keypad_scan(io);
        vTaskDelay(10);
        keys = keypad_scan(io);
        vTaskDelay(55);
        CHECK(!strcmp(lines[0], "菜单1/7"));
        tap(KEY_BACK);
        CHECK(!strcmp(large_frequency, "145.50625"));
    }

    /* A real chord during a pending tap must still cancel the shortcut. */
    keys = KEY_MENU;
    vTaskDelay(55);
    tap(KEY_AMBIGUOUS | KEY_MENU | KEY_1);
    CHECK(!strcmp(large_frequency, "145.50625"));
}

static void command(const char *text, const char *expected)
{
    serial_input = text;
    serial_output[0] = '\0';
    vTaskDelay(70);
    if (!strstr(serial_output, expected)) {
        semihost(4, text);
        semihost(4, serial_output);
    }
    CHECK(strstr(serial_output, expected));
}

static void queue_hf_reply(uint8_t command, uint8_t status, const uint8_t *payload, size_t size)
{
    uint8_t direction = (command == HF6853_RUNTIME_PA_BIAS || command == HF_CMD_VERSION || command >= HF_CMD_APRS_RX)
                        ? HF_DIRECTION_MODULE : 1;
    reply_size = hf6853_make_frame(hf_reply, sizeof hf_reply, command, direction, status, payload, size);
    CHECK(reply_size == HF6853_FRAME_OVERHEAD + size);
    reply_at = 0;
}

static void start_dmr_call(void)
{
    static const uint8_t call[] = {2, 0, 0, 0, 0x91, 0, 0, 0x12, 0x34};
    queue_hf_reply(0x06, 0x60, call, sizeof call);
}

static void verify_dmr_call(void)
{
    start_dmr_call();
    vTaskDelay(220);
    CHECK(dmr_audio && led == BOARD_LED_RX && strstr(lines[0], "dBm") &&
          strcmp(large_frequency, "00001234") == 0 && strstr(lines[33], "来话") && strstr(lines[33], "T1"));
    CHECK(strstr(lines[49], "回呼") && strstr(lines[49], "A/B") && strcmp(channel_title, "菜单") == 0);
}

static void inject_fifo(const uint8_t *bytes, unsigned size)
{
    for (unsigned i=0; i<size; i+=2) {
        rf[0x5f]=bytes[i] | (i+1<size ? bytes[i+1]<<8 : 0);
        radio_irq=0x1000 | (i ? 0 : 2);
        vTaskDelay(7);
        CHECK(!radio_irq);
    }
    vTaskDelay(230);
}

static unsigned selected_y, focus_y;
static bool input_frame, caret;

static void __attribute__((noinline)) verify_packets(void)
{
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(selected_y==16 && focus_y==16);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strstr(lines[0],"MDC1200"));
    /* Type a new ID with both numeric and alphabetic modes. */
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(input_frame && caret);
    tap(KEY_1);
    tap(KEY_2);
    tap(KEY_HASH);
    tap(KEY_2);
    tap(KEY_3);
    tap(KEY_MENU);
    CHECK(strstr(lines[32],"12AD"));
    tap(KEY_MENU);
    CHECK(input_frame && caret && strstr(lines[24],"12AD"));
    tap(KEY_9);
    tap(KEY_MENU);
    CHECK(input_frame && caret && !strcmp(lines[24],"9"));
    tap(KEY_BACK);
    CHECK(strstr(lines[32],"12AD"));
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(strstr(lines[0],"应用范围"));
    tap(KEY_MENU);
    CHECK(rf[0x59]==0x1008 && rf[0x5a]==0x7240);
    static const uint8_t mdc[] = {0xb6,0x21,0xc0,0xc6,0xfa,0x2a,0x4c,0xf9,0xff,0xed,0xeb,0x0c,0xc5,0x33};
    inject_fifo(mdc,sizeof mdc);
    CHECK(strstr(lines[49],"1234"));
    supply_voltage=true;
    vTaskDelay(1100);
    keys=KEY_PTT;
    vTaskDelay(80);
    CHECK(led==BOARD_LED_TX && (rf[0x59]&0x0800) && !(rf[0x30]&4));
    radio_irq=0x8000;
    vTaskDelay(15);
    CHECK(led==BOARD_LED_TX && (rf[0x30]&4));
    keys=0;
    vTaskDelay(90);
    CHECK(led!=BOARD_LED_TX);
    for (unsigned i=0; i<2; ++i) {
        tap(KEY_MENU);
        tap(KEY_UP);
        tap(KEY_UP);
        tap(KEY_MENU);
        tap(KEY_DOWN);
        tap(KEY_MENU);
        CHECK(selected_y==(i ? 48 : 32) && focus_y==selected_y);
        if (!i) tap(KEY_DOWN);
        tap(KEY_MENU);
        CHECK(strstr(lines[0],"APRS"));
        CHECK(strstr(lines[16],i ? "发位置" : "未启用"));
        tap(KEY_MENU);
        CHECK(selected_y == (i ? 32 : 0) && focus_y == (i ? 32 : 16));
        tap(KEY_DOWN);
        tap(KEY_MENU);
        tap(KEY_MENU);
        CHECK(rf[0x59]==0x1008 && rf[0x5a]==0xfefe && rf[0x2b]==0x0700 && rf[0x70]==0x0000);
        tap_front(FRONT_GREEN);
        CHECK(selected_y==48 && focus_y==48);
        tap(KEY_UP);
        tap(KEY_MENU);
        CHECK(strstr(lines[0],"MDC1200") && strstr(lines[16],"启用信令"));
        tap(KEY_MENU);
        CHECK(strstr(lines[0],"应用范围"));
        tap(KEY_BACK);
        CHECK(packet_active_mode()==(i ? APRS_MESSAGE : APRS_POSITION));
        tap(KEY_BACK);
        tap(KEY_BACK);
        keys=KEY_PTT;
        vTaskDelay(90);
        CHECK(afsk_active && led==BOARD_LED_TX && !(rf[0x30]&4));
        afsk_done=true;
        vTaskDelay(100);
        CHECK(!afsk_active && led!=BOARD_LED_TX && !(rf[0x36]&0x80));
        keys=0;
        vTaskDelay(80);
        if (!i) {
            inject_fifo(sent_bits.bytes+4,(sent_bits.bits+7)/8-4);
            CHECK(strstr(lines[16],"POS N0CALL-7") && strstr(lines[32],"3112.0N 12130.0E"));
            tap(KEY_BACK);
            CHECK(!strstr(lines[16],"POS N0CALL-7"));
        } else {
            static AprsDecoder rx;
            PacketReport report;
            bool ok=false;
            for (unsigned j=0; j<sent_bits.bits; ++j)
                ok |= aprs_receive(&rx,sent_bits.bytes[j/8] & (128u>>(j%8)),&report);
            CHECK(ok && !strcmp(report.to,"TEST-1") && !strcmp(report.text,"Hello world"));
            static PacketConfig incoming={.call="TEST-1",.target="N0CALL-7",.mode=APRS_MESSAGE,.text="On air"};
            static PacketBits incoming_bits;
            CHECK(aprs_encode(&incoming,&incoming_bits));
            inject_fifo(incoming_bits.bytes+4,(incoming_bits.bits+7)/8-4);
            CHECK(strstr(lines[16],"MSG TEST-1") && strstr(lines[32],"On air"));
            tap(KEY_MENU);
            CHECK(strstr(lines[0],"MSG TEST-1") && strstr(lines[32],"On air"));
            tap(KEY_BACK);
            keys=KEY_PTT;
            vTaskDelay(75);
            CHECK(afsk_active);
            keys=0;
            vTaskDelay(60);
            CHECK(!afsk_active && !(rf[0x36]&0x80));
        }
    }
    /* Verify Yaesu-style APRS Message list and Call log (Station list + Message list). */
    tap(KEY_MENU);
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    CHECK(strcmp(lines[0], "菜单4/7") == 0 && strcmp(channel_title, "短消息") == 0);
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "消息列表") && strstr(lines[16], "TEST-1"));
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "MSG TEST-1") && strstr(lines[32], "On air"));
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap(KEY_DOWN);
    CHECK(strcmp(lines[0], "菜单5/7") == 0 && strcmp(channel_title, "APRS 列表") == 0);
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "APRS 列表") && strstr(lines[16], "台站列表") && strstr(lines[32], "消息列表"));
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "台站列表") && strstr(lines[16], "TEST-1") && strstr(lines[32], "N0CALL-7"));
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "POS N0CALL-7") && strstr(lines[16], "3112.00N"));
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "消息列表") && strstr(lines[16], "TEST-1"));
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap_front(FRONT_GREEN);
    CHECK(selected_y==48 && focus_y==48);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strstr(lines[16],"无信令") && focus_y==32);
    tap(KEY_MENU);
    CHECK(packet_active_mode()==PACKET_OFF && stock_le16(mode_flash)==0xb005);
    tap_front(FRONT_GREEN);
    CHECK(selected_y==16 && focus_y==16);
    tap(KEY_BACK);
    supply_voltage=false;
    vTaskDelay(550);
}

/* Avoid a stack slot for each by-value RadioStatus in the long UI scenario. */
static __attribute__((noinline)) DmrPhase observed_phase(void)
{
    return radio_read_status().dmr.phase;
}

static __attribute__((noinline)) void verify_hf_aprs(void)
{
    hf_aprs_build=true;
    queue_hf_reply(HF_CMD_VERSION,0,hf_aprs_version==16 ? multi_version : (const uint8_t[]){2,0,1,15,'Y','S','F','4'},8);
    vTaskDelay(20);
    tap(KEY_6); tap(KEY_MENU);
    vTaskDelay(1700);
    CHECK(packet_active_mode()==APRS_LISTEN);
    CHECK(hf_aprs_configs==1 && radio_read_status().fm.hf_aprs && radio_read_status().fm.valid);
    static uint8_t hf_data[]={0,0,0x82,0xa0,0xa4,0xa6,0x40,0x40,0x60,0x9c,0x60,0xa8,0x8a,0xa6,0xa8,0x63,0x3,0xf0,0x21,0x33,0x31,0x31,0x32,0x2e,0x30,0x30,0x4e,0x2f,0x31,0x32,0x31,0x33,0x30,0x2e,0x30,0x30,0x45,0x2d,0x48,0x46,0x36,0x38,0x35,0x33,0xeb,0x42};
    PacketStats before_hf, after_hf;
    radio_read_packet_stats(&before_hf);
    queue_hf_reply(HF_CMD_APRS_FRAME,0x60,hf_data,sizeof hf_data);
    vTaskDelay(20);
    memcpy(hf_data,hf_aprs_token,2);
    hf_data[19]^=1;
    queue_hf_reply(HF_CMD_APRS_FRAME,0x60,hf_data,sizeof hf_data);
    vTaskDelay(20);
    radio_read_packet_stats(&after_hf);
    CHECK(after_hf.hf_listening && after_hf.decoded==before_hf.decoded);
    hf_data[19]^=1;
    queue_hf_reply(HF_CMD_APRS_FRAME,0x60,hf_data,sizeof hf_data);
    vTaskDelay(100);
    radio_read_packet_stats(&after_hf);
    CHECK(after_hf.hf_decoded==before_hf.hf_decoded+1 && led==BOARD_LED_RX);
    PacketReport rx_hf;
    radio_read_packet(&rx_hf);
    CHECK(!strcmp(rx_hf.from,"N0TEST-1") && !strcmp(rx_hf.text,"3112.00N/12130.00E-"));
    tap(KEY_PTT);
    CHECK(!afsk_active && led!=BOARD_LED_TX);
    supply_voltage=true;
    detector=0;
    vTaskDelay(550);
    for (unsigned i=0; i<2; ++i) {
        tap_front(FRONT_GREEN);
        tap(KEY_MENU);
        tap(KEY_MENU);
        tap(KEY_DOWN);
        tap(KEY_MENU);
        tap(KEY_MENU);
        CHECK(packet_active_mode()==(i ? APRS_MESSAGE : APRS_POSITION));
        CHECK(radio_read_status().fm.hf_aprs && !analog_route);
        keys=KEY_PTT;
        vTaskDelay(35);
        CHECK(!afsk_active && !(rf[0x36]&0x80));
        vTaskDelay(150);
        CHECK(!powered && analog_route);
        CHECK(afsk_active && led==BOARD_LED_TX);
        afsk_done=true;
        vTaskDelay(110);
        CHECK(!afsk_active && !(rf[0x36]&0x80) && led!=BOARD_LED_TX);
        keys=0;
        vTaskDelay(1550);
        CHECK(powered && !analog_route && radio_read_status().fm.hf_aprs);
        CHECK(hf_aprs_configs==2+i);
        radio_read_packet_stats(&before_hf);
        queue_hf_reply(HF_CMD_APRS_FRAME,0x60,hf_data,sizeof hf_data);
        vTaskDelay(40);
        radio_read_packet_stats(&after_hf);
        CHECK(after_hf.hf_decoded==before_hf.hf_decoded);
        memcpy(hf_data,hf_aprs_token,2);
        queue_hf_reply(HF_CMD_APRS_FRAME,0x60,hf_data,sizeof hf_data);
        vTaskDelay(80);
        radio_read_packet_stats(&after_hf);
        CHECK(after_hf.hf_decoded==before_hf.hf_decoded+1 && after_hf.hf_ready==2+i);
        tap(KEY_BACK);
    }
    /* Releasing during radio handoff must not queue a later burst. */
    keys=KEY_PTT;
    vTaskDelay(30);
    keys=0;
    vTaskDelay(140);
    CHECK(!afsk_active && !(rf[0x36]&0x80));
    vTaskDelay(1500);
    CHECK(hf_aprs_configs==4 && radio_read_status().fm.hf_aprs);
    tap(KEY_7); tap(KEY_MENU);
    vTaskDelay(220);
    CHECK(analog_route && !radio_read_status().fm.hf_aprs);
    hf_aprs_reject=true;
    bk_conflict=true;
    tap(KEY_6); tap(KEY_MENU);
    vTaskDelay(2050);
    CHECK(hf_aprs_configs==5 && analog_route && rf[0x5a]==0xfefe);
    CHECK(bad_bk_reads>=4 && !powered && radio_read_status().fm.valid);
    radio_read_packet_stats(&after_hf);
    CHECK(after_hf.hf_fallback==1);
    bk_conflict=false;
    hf_aprs_reject=false;
    hf_aprs_version=16;
    tap(KEY_4); tap(KEY_3); tap(KEY_MENU);
    vTaskDelay(1800);
    tap(KEY_6); tap(KEY_MENU);
    vTaskDelay(1800);
    CHECK(radio_read_status().fm.hf_aprs && radio_read_status().fm.valid && !analog_route);
    if (packet_active_mode()==APRS_LISTEN) {
        tap_front(FRONT_GREEN);
        tap(KEY_MENU); tap(KEY_MENU); tap(KEY_DOWN); tap(KEY_MENU); tap(KEY_MENU);
        vTaskDelay(1800);
    }
    CHECK(packet_active_mode()==APRS_MESSAGE || packet_active_mode()==APRS_POSITION);
    unsigned tunes=hf_aprs_configs, boots=version_requests;
    keys=KEY_PTT;
    vTaskDelay(90);
    CHECK(hf_aprs_keys==1 && !afsk_active && powered && !analog_route && led==BOARD_LED_TX);
    queue_hf_reply(HF_CMD_APRS_FRAME,HF_APRS_SENT,(uint8_t[]){0xff,0xff},2);
    vTaskDelay(30);
    CHECK(radio_read_status().fm.transmitting);
    queue_hf_reply(HF_CMD_APRS_FRAME,HF_APRS_SENT,hf_aprs_token,2);
    vTaskDelay(120);
    CHECK(!radio_read_status().fm.transmitting && radio_read_status().fm.valid && led!=BOARD_LED_TX);
    CHECK(hf_aprs_keys==1 && hf_aprs_configs==tunes && powered && !analog_route);
    keys=0;
    vTaskDelay(60);
    keys=KEY_PTT;
    vTaskDelay(90);
    CHECK(hf_aprs_keys==2 && radio_read_status().fm.transmitting);
    keys=0;
    vTaskDelay(50);
    CHECK(hf_aprs_cancels==1 && !radio_read_status().fm.transmitting);
    CHECK(hf_aprs_configs==tunes && version_requests==boots && !analog_route);
    radio_read_packet_stats(&before_hf);
    memcpy(hf_data,hf_aprs_token,2);
    queue_hf_reply(HF_CMD_APRS_FRAME,0x60,hf_data,sizeof hf_data);
    vTaskDelay(90);
    radio_read_packet_stats(&after_hf);
    CHECK(after_hf.hf_decoded==before_hf.hf_decoded+1 && after_hf.hf_listening);
    tap(KEY_BACK);
    hf_aprs_reject=true;
    keys=KEY_PTT;
    vTaskDelay(120);
    CHECK(hf_aprs_keys==3 && radio_read_status().fm.tx_blocked && !afsk_active && !analog_route);
    keys=0;
    hf_aprs_reject=false;
    vTaskDelay(60);
    hf_aprs_drop=true;
    keys=KEY_PTT;
    vTaskDelay(850);
    CHECK(hf_aprs_keys==4 && hf_aprs_cancels==2 && !radio_read_status().fm.valid);
    CHECK(!afsk_active && !analog_route && led!=BOARD_LED_TX);
    keys=0;
    hf_aprs_drop=false;
    vTaskDelay(80);
    semihost(4,"Native APRS single packet, stale completion, release, denial, ACK loss, RX without retune OK\n");
    hf_aprs_build=false;
    tap(KEY_4); tap(KEY_3); tap(KEY_MENU);
    vTaskDelay(1700);
    CHECK(observed_phase()==DMR_LISTENING);
    semihost(4,"HF APRS RX/POS/MSG, PTT handoff, stale token, FCS and BK readback recovery OK (mocked HF)\n");
}

static void check_ui(void *argument)
{
    (void)argument;
    vTaskDelay(100);
    CHECK(power_ons == 1 && strcmp(lines[0], "--dBm") == 0 && font_attached);
    CHECK(strcmp(large_frequency, "145.50000") == 0);
    CHECK(strstr(lines[33], "AVFO S7") && strstr(lines[33], "6.25 KHZ"));
    CHECK(strstr(status_line, "VFO SLOT=0 RX=145.50000 MHZ PAGE=HOME"));
    supply_voltage = true;
    vTaskDelay(9650);
    CHECK(!powered && power_ons == 1 && analog_route && swd_pins && led == BOARD_LED_OFF);
    vTaskDelay(400);
    CHECK(!swd_pins && led == BOARD_LED_RX);
    CHECK(strcmp(lines[0], "-80dBm") == 0);
    CHECK(strstr(lines[33], "接收") && strstr(lines[49], "信令") && strstr(lines[49], "A/B") &&
          strcmp(channel_title, "菜单") == 0);
    detector = 0;
    vTaskDelay(100);
    CHECK(!resume_writes);
    tap(KEY_BACK);
    CHECK(resume_writes == 1 && resume_record[3] == 3);
    CHECK(strcmp(channel_title, "上海BR4AD") == 0 && !*large_frequency);
    CHECK(strstr(lines[32], "BZ1/0006") && strstr(lines[32], "FM-W"));
    tap(KEY_MENU);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "区域") == 0 && strcmp(lines[32], "测试区域") == 0);
    tap(KEY_BACK);
    tap(KEY_BACK);
    detector = 0;
    tap(KEY_STAR);
    vTaskDelay(260);
    CHECK(strstr(lines[32], "BZ1/0007"));
    CHECK(strcmp(channel_title, "未命名信道") == 0 && !*large_frequency);
    CHECK(home_icons[SCAN_ICON][2] == 0xff);
    CHECK(rf[0x59]!=0x1008);
    CHECK(resume_writes == 1 && stock_le16(resume_record+10)==5);
    tap(KEY_7);
    tap(KEY_MENU);
    CHECK(strstr(lines[32], "BZ1/0007"));
    CHECK(rf[0x59]==0x1008 && rf[0x5a]==0x7240);
    CHECK(resume_writes == 2 && stock_le16(resume_record+10)==6 && resume_record[13]==0);
    fault_address = STOCK_CHANNEL_BASE + 5 * STOCK_RECORD_SIZE;
    fault_reads = 2;
    tap(KEY_DOWN);
    CHECK(strstr(lines[32], "BZ1/0006") && fault_reads == 0);
    CHECK(rf[0x59]!=0x1008);
    fault_address = STOCK_CHANNEL_BASE + 6 * STOCK_RECORD_SIZE;
    fault_reads = 3;
    tap(KEY_UP);
    CHECK(strstr(lines[32], "BZ1/0006") && strstr(lines[49], "读信道失败"));
    tap(KEY_UP);
    CHECK(strstr(lines[32], "BZ1/0007"));
    CHECK(rf[0x59]==0x1008 && rf[0x5a]==0x7240);
    unsigned before = detector_reads;
    vTaskDelay(100);
    /* 20 idle sync checks + 5 FM samples per 100 ms, with tick margin. */
    CHECK(detector_reads - before <= 28 && detector_reads - before >= 18);
    for (unsigned i = 0; i < 8; ++i) {
        bool mdc = (i & 1u) != 0;
        keys = mdc ? KEY_UP : KEY_DOWN;
        vTaskDelay(35);
        CHECK(strstr(lines[32], mdc ? "BZ1/0007" : "BZ1/0006"));
        CHECK((rf[0x59] == 0x1008) == mdc);
        keys = 0;
        vTaskDelay(30);
    }
    CHECK(resume_writes == 12);
    tap(KEY_DOWN);
    tap_front(FRONT_GREEN);
    CHECK(!strcmp(lines[0],"信令") && !strcmp(lines[16],"无") && selected_y==16);
    CHECK(!strcmp(lines[32],"MDC1200") && !strcmp(lines[48],"APRS"));
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strstr(lines[0],"APRS") && strstr(lines[32],"呼号"));
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(input_frame && caret);
    tap(KEY_BACK);
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(focus_y==16 && strstr(lines[16],"仅接收"));
    tap(KEY_MENU);
    CHECK(strstr(lines[0],"应用范围"));
    tap(KEY_BACK);
    tap(KEY_BACK);
    CHECK(stock_le16(mode_flash)!=0xb005 && strstr(lines[0],"APRS"));
    tap(KEY_UP);
    CHECK(strstr(lines[48],"接收记录"));
    tap(KEY_MENU);
    CHECK(strstr(lines[16],"台站列表") && strstr(lines[32],"消息列表"));
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strstr(lines[0],"消息列表"));
    tap(KEY_BACK);
    tap(KEY_BACK);
    CHECK(strstr(lines[0],"APRS") && focus_y==48);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(focus_y==16 && strstr(lines[16],"仅接收"));
    tap(KEY_MENU);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(stock_le16(mode_flash)==0xb005 && rf[0x59]==0x1008 && rf[0x5a]==0xfefe);
    tap_front(FRONT_GREEN);
    CHECK(selected_y==48 && focus_y==48);
    tap(KEY_DOWN);
    CHECK(selected_y==48 && focus_y==16);
    tap(KEY_MENU);
    CHECK(strstr(lines[16],"无信令"));
    tap(KEY_BACK);
    CHECK(selected_y==48 && focus_y==16);
    CHECK(packet_active_mode()==APRS_LISTEN && stock_le16(mode_flash)==0xb005);
    tap(KEY_BACK);
    /* Verify APRS RX-only applies the same 5 ms idle poll throttle as MDC1200. */
    unsigned aprs_before = detector_reads;
    vTaskDelay(100);
    CHECK(detector_reads - aprs_before <= 28 && detector_reads - aprs_before >= 18);
    tap(KEY_UP);
    CHECK(rf[0x5a]==0x7240);
    tap(KEY_DOWN);
    CHECK(rf[0x59]==0x1008 && rf[0x5a]==0xfefe);
    tap(KEY_PTT);
    CHECK(!afsk_active && led!=BOARD_LED_TX);
    tap(KEY_UP);
    tap(KEY_AMBIGUOUS | KEY_DOWN | KEY_BACK);
    CHECK(strstr(lines[32], "BZ1/0007"));
    tap(KEY_AMBIGUOUS | KEY_MENU | KEY_UP);
    CHECK(strstr(lines[32], "BZ1/0007"));
    tap(KEY_5);
    tap(KEY_MENU);
    CHECK(strstr(lines[32], "BZ1/0007") && strstr(lines[49], "空信道"));
    tap(KEY_2);
    tap(KEY_MENU);
    CHECK(strstr(lines[32], "BZ1/0007") && strstr(lines[49], "信道配置不支持"));
    tap(KEY_9);
    tap(KEY_MENU);
    CHECK(strstr(lines[32], "BZ1/0007") && strstr(lines[49], "AM 解调待实现"));
    fault_address = 0x5e000;
    fault_reads = 3;
    tap(KEY_4);
    tap(KEY_MENU);
    CHECK(strstr(lines[32], "BZ1/0007") && strstr(lines[49], "读信道失败"));
    tap(KEY_8);
    tap(KEY_MENU);
    CHECK(strstr(lines[32], "BALL/0008") && strstr(lines[49], "已切到全信道"));
    CHECK(resume_record[13]==ALL_CHANNELS && stock_le16(resume_record+10)==7);
    supply_voltage = false;
    keys = KEY_HASH;
    vTaskDelay(740);
    keys = 0;
    vTaskDelay(80);
    CHECK(strstr(lines[0], "区域"));
    tap(KEY_DOWN);
    fault_address = STOCK_ZONE_BASE;
    fault_reads = 3;
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "读区域失败"));
    tap(KEY_MENU);
    CHECK(strstr(lines[32], "BZ1/0007"));
    tap(KEY_HASH);
    CHECK(strstr(lines[33], "BVFO"));
    tap(KEY_HASH);
    CHECK(strstr(lines[32], "BZ1/0007"));
    tap(KEY_BACK);
    CHECK(strstr(lines[33], "AVFO") && strcmp(large_frequency, "145.50000") == 0);
    tap(KEY_SIDE1);
    CHECK(strcmp(lines[49], "高功率") == 0 && power_glyph == 'H' && strcmp(large_frequency, "145.50000") == 0);
    tap(KEY_SIDE1);
    CHECK(strcmp(lines[49], "超低功率") == 0 && strstr(lines[33], "AVFO") && power_glyph == 'U');
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    for (unsigned i = 0; i < FM_EDIT_POWER; ++i) {
        tap(KEY_DOWN);
    }
    tap(KEY_MENU);
    CHECK(strstr(lines[48], "超低功率") && selected_y==48 && focus_y==48);
    tap(KEY_DOWN);
    CHECK(!strcmp(lines[16], "低功率") && selected_y==48 && focus_y==16);
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap(KEY_BACK);
    CHECK(strstr(lines[33], "AVFO") && power_glyph == 'U');
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "超低档不能保存"));
    tap(KEY_BACK);
    tap(KEY_BACK);
    detector = 0;
    vTaskDelay(250);
    keys = KEY_SIDE2;
    vTaskDelay(250);
    CHECK(strcmp(lines[49], "监听") == 0 && strcmp(large_frequency, "145.50000") == 0);
    keys = 0;
    vTaskDelay(250);
    CHECK(strcmp(lines[49], "监听") != 0);
    detector = 2;
    tap(KEY_UP);
    CHECK(strcmp(large_frequency, "145.50625") == 0);
    tap(KEY_PTT | KEY_SIDE1);
    CHECK(strcmp(large_frequency, "145.50625") == 0 && rf[0x36] == 0);
    supply_voltage = true;
    vTaskDelay(520);
    keys = KEY_PTT;
    vTaskDelay(250);
    CHECK(led == BOARD_LED_TX && strstr(lines[0], "dBm") && strstr(lines[33], "发射") &&
          strcmp(channel_title, "松开结束") == 0 && rf[0x36] == 0x50c0);
    stall_display();
    keys = 0;
    vTaskDelay(30);
    CHECK(frame_stalled && led != BOARD_LED_TX && rf[0x36] == 0x0040);
    vTaskDelay(650);
    CHECK(led == BOARD_LED_RX && strstr(lines[33], "接收") && strstr(lines[49], "信令"));
    detector = 0;
    supply_voltage = false;
    tap(KEY_SIDE1);
    CHECK(strcmp(lines[49], "低功率") == 0 && strstr(lines[33], "AVFO") && power_glyph == 'L');
    tap(KEY_4);
    tap(KEY_3);
    tap(KEY_8);
    CHECK(strcmp(large_frequency, "438") == 0);
    tap(KEY_BACK);
    CHECK(strcmp(large_frequency, "145.50625") == 0);
    tap(KEY_1);
    tap(KEY_4);
    tap(KEY_5);
    tap(KEY_5);
    tap(KEY_0);
    tap(KEY_6);
    tap(KEY_2);
    tap(KEY_5);
    CHECK(strcmp(large_frequency, "145.50625") == 0);

    check_menu_release();
    keys = KEY_MENU;
    vTaskDelay(760);
    keys = 0;
    vTaskDelay(80);
    CHECK(strstr(lines[0], "模拟设置") && strstr(lines[32], "静噪"));
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "静噪"));
    tap(KEY_BACK);
    tap(KEY_BACK);
    CHECK(strcmp(large_frequency, "145.50625") == 0);

    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "菜单1/7") == 0 && strcmp(channel_title, "联系人") == 0 && analog_route);
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    CHECK(strcmp(lines[0], "菜单3/7") == 0 && strcmp(channel_title, "信道列表") == 0);
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "DMR") && strstr(lines[16], "0004") && strstr(lines[32], "0006"));
    CHECK(strstr(lines[32], "上海BR4AD") && strstr(lines[48], "0007未命名") && analog_route);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strstr(lines[32], "AALL/0006") && strcmp(channel_title, "上海BR4AD") == 0 && !*large_frequency && analog_route);
    tap(KEY_HASH);
    CHECK(strstr(lines[33], "AVFO") && strcmp(large_frequency, "145.50625") == 0);
    tap(KEY_HASH);
    CHECK(strstr(lines[32], "AALL/0006"));
    tap(KEY_STAR);
    CHECK(home_icons[SCAN_ICON][2] == 0xff);
    tap(KEY_SIDE1);
    CHECK(power_glyph == 'H' && home_icons[SCAN_ICON][2] == 0);
    tap(KEY_SIDE1);
    vTaskDelay(520);
    CHECK(strstr(lines[32], "AALL/0006") && power_glyph == 'U');
    tap(KEY_SIDE1);
    CHECK(power_glyph == 'L');

    /* Confirm an APRS channel follows user power, then check a fixed neighbour. */
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_UP);
    CHECK(strcmp(channel_title, "编程 (APRS)") == 0);
    tap(KEY_MENU);
    tap(KEY_MENU);
    CHECK(strstr(lines[0],"APRS") && focus_y==16);
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "信道功率"));
    tap(KEY_HASH);
    tap(KEY_DOWN);
    CHECK(strstr(lines[0], "全局用户功率") && !strcmp(lines[32], "高功率") && focus_y==32 && selected_y==16);
    tap(KEY_MENU);
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap(KEY_BACK);
    CHECK(power_glyph == 'H' && stock_le16(power_flash) == 0xb405);
    tap(KEY_BACK);
    CHECK(power_glyph == 'L' && strstr(lines[32], "BZ1/0007"));
    tap(KEY_BACK);
    CHECK(power_glyph == 'H' && strstr(lines[32], "AALL/0006"));

    reply_to_hf = true;
    reject_profile = true;
    tap(KEY_4);
    tap(KEY_MENU);
    vTaskDelay(950);
    CHECK(strstr(lines[32], "AALL/0004") && strstr(lines[32], "DMR") && strcmp(lines[49], "按星键重试") == 0);
    CHECK(strcmp(channel_title, "上海BR4AD") == 0 && !*large_frequency);
    reject_profile = false;
    tap(KEY_STAR);
    vTaskDelay(1300);
    CHECK(strstr(lines[49], "呼叫A/B") && power_ons >= 3 && led == BOARD_LED_OFF);
    tap(KEY_SIDE1);
    vTaskDelay(220);
    CHECK(power_glyph == 'H' && hf_power == 1 && strcmp(lines[49], "数字高功率") == 0);
    tap(KEY_SIDE1);
    vTaskDelay(220);
    CHECK(power_glyph == 'U' && hf_power == 0 && hf_bias_writes == 1);
    tap(KEY_4);
    tap(KEY_3);
    tap(KEY_MENU);
    vTaskDelay(220);
    CHECK(power_glyph == 'L' && hf_frequency_hz == 145500000u && hf_bias_writes == 1);
    tap(KEY_4);
    tap(KEY_MENU);
    vTaskDelay(220);
    CHECK(power_glyph == 'U' && hf_frequency_hz == 438500000u && hf_bias_writes == 2);
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "数字功率") && strstr(lines[48], "超低功率") && selected_y==48);
    tap(KEY_HASH);
    CHECK(strstr(lines[0], "全局用户功率") && !strcmp(lines[32], "高功率") && focus_y==32);
    tap(KEY_UP);
    tap(KEY_MENU);
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap(KEY_BACK);
    vTaskDelay(220);
    CHECK(power_glyph == 'L' && hf_power == 0 && hf_bias_writes == 2);
    CHECK(stock_le16(power_flash+4) == 0xb003 && user_power() == FM_POWER_LOW);
    tap_front(FRONT_GREEN);
    CHECK(strstr(lines[0], "呼叫目标") && input_frame && caret);
    tap_front(FRONT_RED);
    CHECK(strstr(lines[32], "AALL/0004") && strstr(lines[32], "DMR"));
    tap_front(FRONT_FOUR_DOTS);
    CHECK(strcmp(lines[0], "菜单1/7") == 0 && strcmp(channel_title, "联系人") == 0);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "联系人") == 0 && strcmp(lines[16], "中继测试") == 0);
    tap(KEY_BACK);
    tap(KEY_UP);
    tap(KEY_UP);
    CHECK(strcmp(lines[0], "菜单6/7") == 0 && strcmp(channel_title, "编程 (数字)") == 0);
    tap_front(FRONT_FOUR_DOTS);
    tap_front(FRONT_FOUR_DOTS);
    CHECK(strcmp(lines[0], "数字设置1/2") == 0);
    tap(KEY_MENU);
    tap(KEY_4);
    tap(KEY_6);
    tap(KEY_0);
    tap(KEY_0);
    tap(KEY_1);
    tap(KEY_MENU);
    CHECK(strstr(lines[16], "00046001"));
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap(KEY_UP);
    CHECK(strcmp(lines[0], "菜单5/7") == 0 && strcmp(channel_title, "呼叫记录 (DMR)") == 0);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "通话记录") == 0 && strstr(lines[16], "00046001") && !*lines[32]);
    tap(KEY_BACK);
    tap(KEY_UP);
    CHECK(strcmp(lines[0], "菜单4/7") == 0 && strcmp(channel_title, "短消息") == 0);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "预设 1/1") == 0);
    tap(KEY_HASH);
    CHECK(strcmp(lines[48], "井键重试") == 0 && flash_writes == 1);
    tap(KEY_BACK | KEY_HASH);
    CHECK(strcmp(lines[0], "菜单4/7") == 0 && strcmp(channel_title, "短消息") == 0 && flash_writes == 1);
    tap(KEY_MENU);
    CHECK(strcmp(lines[48], "井键重试") == 0);
    flash_locked = false;
    tap(KEY_HASH);
    CHECK(strcmp(lines[48], "已存为草稿") == 0 && flash_writes == 3);
    CHECK(draft[0] == SMS_DRAFT && memcmp(draft + SMS_BODY_OFFSET, "TEST", 4) == 0);
    tap(KEY_BACK);
    vTaskDelay(400);
    keys = KEY_PTT;
    vTaskDelay(200);
    keys = KEY_PTT | KEY_BACK;
    vTaskDelay(250);
    CHECK(strstr(lines[32], "AALL/0004") && strstr(lines[32], "DMR") && strstr(lines[49], "呼叫A/B"));
    keys = 0;
    vTaskDelay(50);
    keys = KEY_PTT;
    vTaskDelay(250);
    CHECK(strcmp(lines[49], "禁止发射") == 0 && led == BOARD_LED_OFF);
    keys = 0;
    vTaskDelay(250);
    tap(KEY_UP);
    CHECK(strstr(lines[32], "AALL/0006"));
    tap(KEY_HASH);
    CHECK(strstr(lines[33], "AVFO"));
    keys = KEY_STAR;
    vTaskDelay(725);
    keys = 0;
    vTaskDelay(55);
    CHECK(home_icons[LOCK_ICON][0] == 0x3c && home_icons[LOCK_ICON][4] == 0x7e);
    keys = KEY_UP;
    vTaskDelay(725);
    keys = 0;
    vTaskDelay(55);
    CHECK(strcmp(large_frequency, "145.50625") == 0);
    keys = KEY_STAR;
    vTaskDelay(725);
    keys = 0;
    vTaskDelay(55);

    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    for (unsigned i = 0; i < 4; ++i) {
        tap(KEY_DOWN);
    }
    tap(KEY_MENU);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(input_frame && caret);
    tap(KEY_8);
    tap(KEY_8);
    tap(KEY_5);
    tap(KEY_MENU);
    CHECK(strstr(lines[32], "88.5") && rf[0x07] == 1827);
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap(KEY_BACK);

    /* Verify switching VFO to DMR and back to FM from the Program menu. */
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    tap(KEY_MENU);
    vTaskDelay(220);
    CHECK(strstr(lines[33], "AVFO DMR") && strstr(lines[33], "T1C1") &&
          observed_phase() == DMR_LISTENING && hf_frequency_hz == 145506250u);
    tap(KEY_UP);
    vTaskDelay(220);
    CHECK(strcmp(large_frequency, "145.51250") == 0 && hf_frequency_hz == 145512500u);
    tap(KEY_DOWN);
    vTaskDelay(220);
    CHECK(strcmp(large_frequency, "145.50625") == 0 && hf_frequency_hz == 145506250u);
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    tap(KEY_MENU);
    vTaskDelay(220);
    CHECK(strstr(lines[33], "AVFO S") && analog_route);

    tap(KEY_MENU);
    tap(KEY_UP);
    CHECK(strcmp(lines[0], "菜单7/7") == 0 && strcmp(channel_title, "设置") == 0);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "设置1/2") == 0);
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    tap(KEY_DOWN);
    tap(KEY_BACK);
    tap(KEY_MENU);
    CHECK(selected_y==32 && focus_y==32);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(led == BOARD_LED_OFF);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(cps_active && !strcmp(lines[0], "电脑写频") && !strcmp(lines[32], "等待连接"));
    CHECK(!strcmp(lines[48], "R0 W0 E0"));
    unsigned writes_before_cps = status_writes;
    vTaskDelay(1100);
    CHECK(status_writes == writes_before_cps);
    tap(KEY_BACK);
    CHECK(!cps_active && status_writes > writes_before_cps && strstr(status_line, "PAGE=TOOLS"));
    CHECK(!strcmp(lines[0], "设置2/2") && !strcmp(lines[48], "电脑写频") && focus_y == 48);
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(cps_active && strcmp(lines[0], "串口调试") == 0);
    CHECK(strstr(serial_output, "DM-UV4R CONSOLE 1"));
    command("help\r\n", "lang [auto|zh|en]");
    command("lang\r", "OK LANG=zh PREF=auto ZH_FONT=1");
    command("lang bogus\r", "ERR usage: lang");
    command("lang en\r", "OK LANG=en PREF=en ZH_FONT=1");
    CHECK(strcmp(lines[0], "Serial console") == 0);
    command("lang auto\r", "OK LANG=zh PREF=auto ZH_FONT=1");
    CHECK(strcmp(lines[0], "串口调试") == 0);
    command("status\n", "RF=SERVICE-OFF");
    command("mdc id 12x4\r", "ERR packet");
    command("mdc id 12ab\r", "OK select");
    command("aprs call N0CALL-7\r", "OK select");
    command("aprs pos 3112.00N/12130.00E-\r", "OK select");
    command("aprs msg TEST-1 Hello world\r", "OK select");
    command("packet\r", "ID=12AB CALL=N0CALL-7 POS=3112.00N/12130.00E- TO=TEST-1");
    CHECK(strstr(serial_output, "SYNC=") && strstr(serial_output, "DECODED="));
    debugger_attached = true;
    command("swd\r", "SWD=OFF");
    CHECK(!swd_pins);
    debugger_attached = false;
    command("swd on extra\r", "ERR");
    CHECK(!swd_pins);
    serial_input = "swd ";
    vTaskDelay(70);
    ++serial_losses;
    command("on\r", "ERR UART input lost");
    CHECK(!swd_pins);
    command("\r", "ERR invalid or overlong input");
    command("swd onn\b\r\n", "SWD=MANUAL");
    CHECK(swd_pins);
    command("led 13\r", "ERR SWD");
    command("swd off\r", "SWD=OFF");
    CHECK(!swd_pins);
    command("led 13\r", "OK PA13");
    CHECK(led == BOARD_LED_TX);
    command("led 14\r", "OK PA14");
    CHECK(led == BOARD_LED_RX);
    command("led off\r", "OK off");
    CHECK(led == BOARD_LED_OFF);
    command("channel show 6\r", "OK SLOT=6 ANALOG RX=");
    command("channel select 99999\r", "ERR slot range");
    command("vfo set 146.520001\r", "ERR frequency");
    command("vfo dmr\r", "OK VFO DMR");
    command("vfo fm\r", "OK VFO FM");
    command("vfo set 146.52000\r", "OK VFO updated");
    command("channel store 6\r", "ERR slot occupied");
    command("channel store 1024\r", "OK stock channel saved");
    StockChannel saved;
    CHECK(stock_channel_decode(&saved, written_channel) && saved.rx_10hz == 14652000u &&
          saved.tx_10hz == 14652000u);
    command("codeplug record 1024\r", "OK DATA=40");
    unsigned queries = version_requests;
    command("version\r", "OK FW=");
    CHECK(strstr(serial_output, " HF=02000000\r\n> ") && bridge == BRIDGE_OFF);
    CHECK(version_requests == queries + 1);
    drop_version_reply = true;
    serial_input = "version\r";
    serial_output[0] = '\0';
    vTaskDelay(pdMS_TO_TICKS(750));
    CHECK(strstr(serial_output, "OK FW=") && strstr(serial_output, " HF=NA\r\n> "));
    CHECK(version_requests == queries + 2 && bridge == BRIDGE_OFF);
    drop_version_reply = false;
    command("hf version\r", "ERR HF offline");
    command("hf on\r", "ERR select a digital channel first");
    command("channel select 4\r", "OK channel selected");
    command("hf clear\r", "OK trace cleared");
    command("hf on\r", "OK HF live RX only");
    vTaskDelay(160);
    CHECK(cps_active && observed_phase() == DMR_LISTENING && hf_frequency_hz == 438500000u);
    command("status\r", "RF=LIVE-RX");
    command("hf bridge probe\r", "ERR run hf off first");
    command("hf bridge lab\r", "ERR run hf off first");
    command("hf trace\r", "TX 683E");
    CHECK(strstr(serial_output, "RX 6882") && strstr(serial_output, "OK LOST=0"));
    command("hf clear\r", "OK trace cleared");
    command("hf version\r", "OK queued");
    command("hf quality\r", "OK queued");
    command("hf trace\r", "TX 6825010195C800010110");
    CHECK(strstr(serial_output, "RX 6825") && strstr(serial_output, "TX 6805"));
    command("channel select 43\r", "OK channel selected");
    vTaskDelay(150);
    CHECK(hf_frequency_hz == 145500000u && observed_phase() == DMR_LISTENING);
    command("hf clear\r", "OK trace cleared");
    command("hf restart\r", "OK queued");
    command("hf quality\r", "ERR HF offline or busy");
    vTaskDelay(1300);
    CHECK(cps_active && observed_phase() == DMR_LISTENING);
    command("hf trace\r", "RX 681A");
    command("hf trace\r", "TX 6849010185B30002010010");
    command("hf stats\r", "OK VER=");
    command("hf uart\r", "OK ORE=0 FE=0 NE=0 PE=0 FULL=0 PEAK=13");
    command("hf clear\r", "OK trace cleared");
    static const uint8_t voice[162] = {[0] = 2, [160] = 0xab, [161] = 0xff};
    queue_hf_reply(0x29, 0, voice, sizeof voice);
    vTaskDelay(10);
    command("hf trace\r", "RX 6829");
    CHECK(strstr(serial_output, "ABFF10\r\nOK LOST=0"));
    for (unsigned i = 0; i < 260; ++i) {
        queue_hf_reply(0x05, 0, (uint8_t[]){41}, 1);
        vTaskDelay(2);
    }
    CHECK(hf_trace_losses() > 0);
    command("hf trace\r", "RX 6805");
    command("hf clear\r", "OK trace cleared");
    command("hf trace\r", "OK LOST=0");
    CHECK(!strstr(serial_output, "RX 6805"));
    start_dmr_call();
    vTaskDelay(30);
    CHECK(dmr_audio);
    command("hf off\r", "OK HF live off");
    vTaskDelay(80);
    CHECK(!dmr_audio && observed_phase() == DMR_IDLE);
    command("hf bridge bogus\r", "ERR usage");
#ifdef HF_BRIDGE_LAB
    command("hf bridge info\r", "OK HF LAB 1");
    serial_input = "hf bridge lab\r";
    serial_output[0] = 0;
    vTaskDelay(440);
    CHECK(bridge == BRIDGE_DUPLEX && !powered && cps_active && !dmr_audio);
    CHECK(strstr(serial_output, "OK HF BRIDGE LAB 115200\r\n"));
    CHECK(!strstr(serial_output, "WAIT") && !strstr(serial_output, "> "));
    serial_input = "hf bridge stop\r";
    vTaskDelay(100);
    CHECK(bridge == BRIDGE_DUPLEX && serial_input && *serial_input);
    bridge_phase = BRIDGE_CONNECT;
    ++bridge_host_count;
    vTaskDelay(3200);
    CHECK(bridge == BRIDGE_OFF && strstr(serial_output, "OK HF BRIDGE CLOSED\r\n> "));
    serial_input = "hf bridge rx\r";
    serial_output[0] = 0;
    vTaskDelay(440);
    CHECK(bridge == BRIDGE_RX && powered);
    serial_input = "exit\rhf bridge lab\r";
    vTaskDelay(100);
    CHECK(bridge == BRIDGE_RX && serial_input && !*serial_input);
    serial_input = "hf bridge stop\r";
    vTaskDelay(160);
    CHECK(bridge == BRIDGE_OFF && !powered && cps_active);
    CHECK(strstr(serial_output, "OK HF BRIDGE CLOSED\r\n> "));
#else
    command("hf bridge lab\r", "ERR usage");
    command("hf bridge info\r", "ERR usage");
#endif
    loader_online = true;
    serial_input = "hf bridge probe\r\n";
    serial_output[0] = 0;
    vTaskDelay(440);
    CHECK(strstr(serial_output, "OK HF BOOT ACK 040E0501E0FC0100\r\n> "));
    CHECK(loader_requests == 1 && bridge == BRIDGE_OFF);
    loader_online = false;
    serial_input = "hf bridge probe\r";
    serial_output[0] = 0;
    vTaskDelay(1250);
    CHECK(strstr(serial_output, "ERR HF BOOT no ACK") && loader_requests > 2);
    serial_input = "hf bridge flash\r";
    serial_output[0] = 0;
    vTaskDelay(180);
    CHECK(strstr(serial_output, "WAIT HF MENU") && bridge == BRIDGE_OFF);
    tap(KEY_MENU);
    keys = KEY_MENU | KEY_1;
    vTaskDelay(80);
    keys = KEY_MENU;
    vTaskDelay(2250);
    keys = 0;
    vTaskDelay(80);
    CHECK(bridge == BRIDGE_OFF && !strstr(serial_output, "OK HF BRIDGE"));
    tap(KEY_BACK);
    CHECK(cps_active && strstr(serial_output, "ERR HF confirmation cancelled"));
    serial_input = "hf bridge flash\r";
    serial_output[0] = 0;
    vTaskDelay(20200);
    CHECK(bridge == BRIDGE_OFF && strstr(serial_output, "ERR HF confirmation") && cps_active);

    for (unsigned i = 0; i < 2; i++) {
        serial_input = i ? "hf bridge flash\r\n" : "hf bridge rx\r";
        serial_output[0] = 0;
        vTaskDelay(420);
        if (i) {
            CHECK(bridge == BRIDGE_OFF && strstr(serial_output, "WAIT HF MENU"));
            keys = KEY_MENU;
            vTaskDelay(1800);
            CHECK(bridge == BRIDGE_OFF);
            vTaskDelay(600);
            keys = 0;
            vTaskDelay(80);
            bridge_phase = BRIDGE_TRANSFER;
            ++bridge_host_count;
        }
        CHECK(bridge == (i ? BRIDGE_DUPLEX : BRIDGE_RX));
        CHECK(powered == (i == 0) && cps_active && !dmr_audio);
        CHECK(strstr(serial_output, i ? "OK HF BRIDGE FLASH" : "OK HF BRIDGE RX"));
        CHECK(!strstr(serial_output, "> "));
        serial_input = "exit\r\003\025status\r";
        tap(KEY_BACK);
        CHECK(bridge != BRIDGE_OFF && !strstr(serial_output, "bye"));
        keys = KEY_BACK;
        if (i) {
            vTaskDelay(1800);
            ++bridge_host_count;
            vTaskDelay(1500);
            CHECK(bridge == BRIDGE_DUPLEX && !strstr(serial_output, "CLOSED"));
            vTaskDelay(1700);
        } else {
            vTaskDelay(2200);
        }
        keys = 0;
        vTaskDelay(80);
        CHECK(bridge == BRIDGE_OFF && cps_active && !serial_input);
        CHECK(strstr(serial_output, "OK HF BRIDGE CLOSED\r\n> "));
    }
    /* Local entry requires a fresh long press, with no PC command.
     * Cover unattended exit before connect, after check, and after CRC. */
    tap(KEY_MENU);
    CHECK(bridge == BRIDGE_OFF && cps_active);
    for (unsigned i = 0; i < 3; ++i) {
        serial_output[0] = 0;
        keys = KEY_MENU;
        vTaskDelay(2450);
        keys = 0;
        CHECK(bridge == BRIDGE_DUPLEX && !powered && strstr(serial_output, "OK HF BRIDGE FLASH"));
        if (i == 0) {
            vTaskDelay(30200);
        } else {
            bridge_phase = i == 1 ? BRIDGE_CONNECT : BRIDGE_TRANSFER;
            ++bridge_host_count;
            if (i == 2) {
                vTaskDelay(4200);
                CHECK(bridge == BRIDGE_DUPLEX);
                /* Replay a sector check followed by the full extension CRC.
                 * The second request must cancel the first idle deadline. */
                HfTransfer transfer = {.phase = BRIDGE_TRANSFER};
                const uint8_t reply[] = {4,14,8,1,0xe0,0xfc,16,0xf2,0x58,0xce,0x1b};
                uint8_t request[] = {1,0xe0,0xfc,9,16,0,0x70,0x18,0,0xff,0x7f,0x18,0};
                for (unsigned n = 0; n < 2; ++n) {
                    for (unsigned j = 0; j < sizeof request; ++j)
                        hf_transfer_host(&transfer, request[j]);
                    bridge_host_count += sizeof request;
                    bridge_phase = transfer.phase;
                    CHECK(bridge_phase == BRIDGE_TRANSFER);
                    if (n) {
                        vTaskDelay(1500);
                        CHECK(bridge == BRIDGE_DUPLEX);
                    }
                    for (unsigned j = 0; j < sizeof reply; ++j)
                        hf_transfer_modem(&transfer, reply[j]);
                    bridge_phase = transfer.phase;
                    CHECK(bridge_phase == BRIDGE_CRC_REPLY);
                    if (!n) vTaskDelay(2000);
                    request[10] = 0xef;
                }
            }
            vTaskDelay(3200);
        }
        CHECK(bridge == BRIDGE_OFF && cps_active && strstr(serial_output, "OK HF BRIDGE CLOSED"));
    }
    vTaskDelay(1200);
    command("status\r", "RF=SERVICE-OFF");
    command("channel select 1024\r", "OK channel selected");
    command("exit\r", "OK bye");
    CHECK(!cps_active && strcmp(lines[0], "设置2/2") == 0);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(!strcmp(lines[0], "全局用户功率"));
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(user_power() == FM_POWER_HIGH && stock_le16(power_flash+8) == 0xc001);
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(user_power() == FM_POWER_LOW);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(selected_y == 16);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap_front(FRONT_RED);
    tap(KEY_4);
    tap(KEY_MENU);
    vTaskDelay(220);
    CHECK(strstr(lines[32], "BZ1/0004") && strstr(lines[32], "DMR") && strstr(lines[49], "呼叫A/B"));
    CHECK(strstr(lines[49], "TG91"));
    verify_dmr_call();
    tap_front(FRONT_GREEN);
    CHECK(strstr(lines[0], "回呼") && strstr(lines[16], "1234") && strstr(lines[32], "91"));
    tap(KEY_UP);
    tap(KEY_BACK);
    /* MENU key still enters the main menu during an active incoming DMR call. */
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "菜单1/7") == 0);
    tap(KEY_BACK);
    CHECK(strstr(lines[0], "dBm") && strcmp(large_frequency, "00001234") == 0 && strstr(lines[33], "来话"));
    keys = KEY_STAR;
    vTaskDelay(725);
    keys = 0;
    vTaskDelay(55);
    CHECK(home_icons[LOCK_ICON][0] == 0x3c && strstr(lines[49], "长按*解锁") && strcmp(large_frequency, "00001234") == 0);
    keys = KEY_STAR;
    vTaskDelay(725);
    keys = 0;
    vTaskDelay(55);
    CHECK(home_icons[LOCK_ICON][0] == 0 && strstr(lines[49], "回呼") && strstr(lines[49], "A/B") && strcmp(channel_title, "菜单") == 0);

    /* The analog handoff still works when the first 0x42 response is lost. */
    unsigned boots_before_switch = power_ons;
    unsigned leaves_before_switch = leave_commands;
    drop_leave_ack = true;
    tap_front(FRONT_RED);
    vTaskDelay(120);
    CHECK(strstr(lines[32], "AALL/1024") && !dmr_audio && analog_route);
    verify_packets();
    tap_front(FRONT_RED);
    vTaskDelay(220);
    CHECK(strstr(lines[32], "BZ1/0004") && strstr(lines[32], "DMR") && !analog_route && strstr(lines[49], "呼叫A/B"));
    CHECK(power_ons == boots_before_switch && leave_commands == leaves_before_switch + 2u);
    verify_dmr_call();

    /* A/B between digital profiles keeps the module up and disposes of the old call. */
    tap_front(FRONT_RED);
    tap(KEY_4);
    tap(KEY_3);
    tap(KEY_MENU);
    vTaskDelay(220);
    CHECK(strstr(lines[32], "AALL/0043") && strstr(lines[32], "DMR") && hf_frequency_hz == 145500000u && strstr(lines[49], "呼叫A/B"));
    tap_front(FRONT_RED);
    vTaskDelay(220);
    verify_dmr_call();
    boots_before_switch = power_ons;
    leaves_before_switch = leave_commands;
    tap_front(FRONT_RED);
    vTaskDelay(220);
    CHECK(strstr(lines[32], "AALL/0043") && strstr(lines[32], "DMR") && !dmr_audio && strstr(lines[49], "呼叫A/B"));
    tap_front(FRONT_RED);
    vTaskDelay(220);
    CHECK(strstr(lines[32], "BZ1/0004") && strstr(lines[32], "DMR") && hf_frequency_hz == 438500000u && strstr(lines[49], "呼叫A/B"));
    CHECK(power_ons == boots_before_switch && leave_commands == leaves_before_switch);
    verify_dmr_call();

    /* Losing a call-end frame must not leave the speaker stuck open. */
    uint32_t bad_before_loss = radio_read_status().hf_stats.invalid_frames;
    ++hf_losses;
    vTaskDelay(220);
    CHECK(radio_read_status().hf_stats.invalid_frames == bad_before_loss);
    CHECK(radio_read_status().hf_dropped == hf_losses);
    CHECK(!dmr_audio && led == BOARD_LED_OFF && observed_phase() == DMR_LISTENING);
    CHECK(power_ons == boots_before_switch && hf_frequency_hz == 438500000u);
    verify_dmr_call();
    queue_hf_reply(6, 0x6c, NULL, 0);
    vTaskDelay(220);
    CHECK(!dmr_audio && power_ons == boots_before_switch && observed_phase() == DMR_LISTENING);
    CHECK(strstr(lines[49], "回呼") && strstr(lines[49], "TG91"));
    tap_front(FRONT_GREEN);
    tap(KEY_UP);
    tap(KEY_MENU);
    vTaskDelay(250);
    CHECK(strstr(lines[49], "ID1234") && led != BOARD_LED_TX);
    verify_dmr_call();

    tap_front(FRONT_RED);
    vTaskDelay(220);
    drop_next_profile_ack = true;
    tap_front(FRONT_RED);
    vTaskDelay(1600);
    CHECK(strstr(lines[32], "BZ1/0004") && strstr(lines[32], "DMR") && strstr(lines[49], "呼叫A/B"));
    CHECK(power_ons == boots_before_switch + 1u && leave_commands == leaves_before_switch);
    verify_dmr_call();
    queue_hf_reply(0x06, 0x6f, NULL, 0);
    vTaskDelay(10);
    CHECK(!dmr_audio);
    stall_display();
    unsigned samples_before_stall = battery_samples;
    start_dmr_call();
    vTaskDelay(15);
    CHECK(frame_stalled && dmr_audio && led == BOARD_LED_RX);
    keys = KEY_BACK;
    vTaskDelay(30);
    keys = 0;
    vTaskDelay(500);
    CHECK(frame_stalled && battery_samples > samples_before_stall && dmr_audio);
    vTaskDelay(250);
    CHECK(strstr(lines[32], "AALL/0043") && strstr(lines[32], "DMR") && !dmr_audio);
    supply_voltage = true;
    vTaskDelay(600);
    queue_hf_reply(0x59, 0, (uint8_t[]){1}, 1);
    vTaskDelay(30);
    CHECK(led == BOARD_LED_RX);
    keys = KEY_PTT;
    vTaskDelay(120);
    CHECK(observed_phase() == DMR_KEYING && led == BOARD_LED_TX);
    vTaskDelay(120);
    CHECK(observed_phase() == DMR_KEYING && led == BOARD_LED_OFF);
    queue_hf_reply(6, 0x61, NULL, 0);
    vTaskDelay(40);
    CHECK(observed_phase() == DMR_TX && led == BOARD_LED_TX);
    queue_hf_reply(0x59, 0, (uint8_t[]){1}, 1);
    vTaskDelay(30);
    CHECK(led == BOARD_LED_TX);
    keys = 0;
    vTaskDelay(50);
    queue_hf_reply(6, 0x62, NULL, 0);
    vTaskDelay(40);
    CHECK(observed_phase() == DMR_LISTENING && led == BOARD_LED_OFF);
    queue_hf_reply(0x59, 0, (uint8_t[]){1}, 1);
    vTaskDelay(30);
    CHECK(led == BOARD_LED_RX);

    /* A repeater ends the call before the operator releases PTT. Fresh
     * activity must not light RX until release, and must not rekey TX. */
    keys = KEY_PTT;
    vTaskDelay(70);
    CHECK(led == BOARD_LED_TX);
    queue_hf_reply(6, 0x61, NULL, 0);
    vTaskDelay(40);
    CHECK(observed_phase() == DMR_TX && led == BOARD_LED_TX);
    queue_hf_reply(6, 0x6e, NULL, 0);
    vTaskDelay(30);
    queue_hf_reply(0x59, 0, (uint8_t[]){1}, 1);
    vTaskDelay(40);
    CHECK(radio_read_status().dmr.busy && led == BOARD_LED_OFF);
    keys = 0;
    vTaskDelay(40);
    CHECK(led == BOARD_LED_RX);

    /* Slot 44 appears after indexing. Verify direct entry on an older HF,
     * then a second boot with an extension-aware simulated HF. */
    ysf_fixture = true;
    tap(KEY_4); tap(KEY_4); tap(KEY_MENU);
    vTaskDelay(1750);
    CHECK(strstr(lines[32], "YSF DN") && strstr(lines[49], "基带不支持"));
    CHECK(!analog_route && !dmr_audio && radio_read_status().dmr.stream_unavailable);
    tap(KEY_PTT);
    CHECK(!ysf_keys && !ysf_configs && led == BOARD_LED_OFF);
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "1/4") && !strcmp(channel_title, "YSF DN"));
    tap(KEY_MENU); tap(KEY_MENU);
    CHECK(strstr(lines[16], "RX DG-ID") && strstr(lines[32], "99"));
    tap(KEY_8); tap(KEY_8); tap(KEY_BACK);
    CHECK(strstr(lines[16], "17"));
    tap(KEY_BACK); tap(KEY_BACK); tap(KEY_BACK);
    ysf_supported = true;
    tap(KEY_4); tap(KEY_4); tap(KEY_MENU);
    keys = KEY_PTT;
    vTaskDelay(1750);
    CHECK(!ysf_keys && ysf_configs == 1 && observed_phase() == DMR_LISTENING);
    keys = 0;
    vTaskDelay(90);
    uint8_t rx_report[13] = {ysf_token[0], ysf_token[1], 16};
    memcpy(rx_report + 3, "BG2ABC    ", 10);
    queue_hf_reply(HF_CMD_YSF_RX, HF_CALL_RX_START, rx_report, sizeof rx_report);
    vTaskDelay(40);
    CHECK(!dmr_audio && led == BOARD_LED_OFF);
    rx_report[2] = 17;
    queue_hf_reply(HF_CMD_YSF_RX, HF_CALL_RX_START, rx_report, sizeof rx_report);
    vTaskDelay(245);
    CHECK(dmr_audio && led == BOARD_LED_RX && strstr(lines[49], "BG2ABC"));
    tap(KEY_PTT);
    CHECK(!ysf_keys);
    vTaskDelay(150);
    CHECK(!dmr_audio && led == BOARD_LED_OFF);
    keys = KEY_PTT;
    vTaskDelay(100);
    CHECK(!ysf_keys && powered && radio_read_status().dmr.ptt_blocked && led == BOARD_LED_OFF);
    keys = 0;
    vTaskDelay(80);
    CHECK(observed_phase() == DMR_LISTENING && !radio_read_status().dmr.ptt_blocked);
    ysf_tx = true;
    tap(KEY_4); tap(KEY_3); tap(KEY_MENU);
    vTaskDelay(1750);
    tap(KEY_4); tap(KEY_4); tap(KEY_MENU);
    vTaskDelay(1750);
    ysf_deny = true;
    keys = KEY_PTT;
    vTaskDelay(110);
    CHECK(ysf_keys == 1 && powered && led == BOARD_LED_OFF && radio_read_status().dmr.ptt_blocked);
    CHECK(observed_phase() == DMR_LISTENING);
    keys = 0;
    vTaskDelay(90);
    ysf_deny = false;
    keys = KEY_PTT;
    vTaskDelay(100);
    CHECK(ysf_keys == 2 && led == BOARD_LED_TX && observed_phase() == DMR_TX);
    keys = 0;
    vTaskDelay(70);
    CHECK(led == BOARD_LED_OFF && observed_phase() == DMR_LISTENING);
    ysf_drop_release = true;
    tap(KEY_PTT);
    vTaskDelay(460);
    CHECK(ysf_keys == 3 && !powered && led == BOARD_LED_OFF && observed_phase() == DMR_ERROR);
    ysf_supported = false;
    /* Reselect the same physical slot with each experimental channel type.
     * Exercise the real UI task, radio task, token checks and speaker gate. */
    for (dv_index=1; dv_index<=4; dv_index++) {
        static const char *const modes[] = {"","NXDN","P25","D-STAR","M17"};
        tap(KEY_4); tap(KEY_4); tap(KEY_MENU);
        vTaskDelay(1750);
        CHECK(dv_configs==dv_index && observed_phase()==DMR_LISTENING);
        CHECK(strstr(lines[32],modes[dv_index]));
        tap(KEY_MENU);
        CHECK(!strcmp(channel_title,modes[dv_index]));
        tap(KEY_MENU); tap(KEY_MENU);
        CHECK(strstr(lines[16],access_name(memory_mode(STOCK_NXDN+dv_index-1))));
        tap(KEY_BACK); tap(KEY_BACK); tap(KEY_BACK);
        uint8_t event[43]={ysf_token[0],ysf_token[1]};
        if (dv_index<3) event[6]=42;
        else if (dv_index==3) memcpy(event+29,"N0TEST  ",8);
        else event[13]=81;
        queue_hf_reply(dv_commands[dv_index]+4,0x60,event,dv_index<3?10:dv_index==3?43:32);
        vTaskDelay(245);
        CHECK(led==BOARD_LED_RX && dmr_audio && strstr(lines[49],dv_index<3?"42":dv_index==3?"N0TEST":"AB"));
        queue_hf_reply(dv_commands[dv_index]+4,0x6f,event,2);
        vTaskDelay(90);
        CHECK(!dmr_audio && led==BOARD_LED_OFF);
        keys=KEY_PTT;
        vTaskDelay(120);
        CHECK(dv_keys==dv_index && led==BOARD_LED_TX && observed_phase()==DMR_TX);
        keys=0;
        vTaskDelay(90);
        CHECK(led==BOARD_LED_OFF && observed_phase()==DMR_LISTENING);
    }
    dv_index=0;
    semihost(4,"NXDN/P25/D-STAR/M17 menus, channel selection, caller, LEDs and PTT OK (mocked HF)\n");
    tap(KEY_4); tap(KEY_3); tap(KEY_MENU);
    vTaskDelay(1750);
    CHECK(observed_phase() == DMR_LISTENING && strstr(lines[32], "DMR"));
    semihost(4, "YSF capability, menus, DG-ID filtering, RX/TX LEDs, PTT interlocks and DMR return OK (mocked HF)\n");

    verify_hf_aprs();

    /* Settings -> Display & Keys -> Language (item 1 on page 1): wrap-around cycle, BACK revert, MENU commit & persist. */
    tap(KEY_MENU);
    tap(KEY_UP);
    CHECK(strcmp(lines[0], "菜单7/7") == 0 && strcmp(channel_title, "设置") == 0);
    tap(KEY_MENU);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "屏幕与按键1/2") == 0 && strstr(lines[16], "语言") && strstr(lines[16], "自动"));
    tap(KEY_MENU);
    /* Up wraps from Auto to English. */
    tap(KEY_UP);
    CHECK(strstr(lines[0], "Language") && !strcmp(lines[48], "English") &&
          selected_y==16 && focus_y==48);
    tap(KEY_BACK);
    CHECK(strcmp(lines[0], "屏幕与按键1/2") == 0 && ((resume_record[3] >> 3) & 3u) == UI_LANG_PREF_AUTO);
    tap(KEY_MENU);
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "Display & keys1/2") == 0 && ((resume_record[3] >> 3) & 3u) == UI_LANG_PREF_EN);
    semihost(4, "MDC1200 and APRS FIFO/PTT, radio, device and keypad scheduling under LCD load, DMR A/B, SWD, shell, CPS, i18n and SMS OK (mocked board)\n");
    semihost(0x20, (uint32_t[]){0x20026u, 0});
    radio_panic();
}

/* Exercise the actual renderers before scheduling the UI task. */
static void check_menu_layouts(void)
{
    static RadioView view;
    view.vfo = (FmSettings){.frequency_10hz=14500000, .tx_10hz=43812500,
                            .tx_admit=2, .power=FM_POWER_HIGH, .tx_limit_ms=60000};
    view.memory_fm = view.vfo;
    view.memory_dmr.channel.time_slot = 2;
    view.memory_dmr.channel.color_code = 15;
    view.memory_dmr.tx_permitted = true;
    view.memory_dmr.contact_id = 0x16777214;
    view.channel.stock = view.memory_dmr.channel;
    view.vfo_dmr = (VfoDmr){.contact_id=16777214, .time_slot=2, .color_code=15};
    for (unsigned lang=0; lang<2; ++lang) {
        ui_i18n_init(true, lang ? UI_LANG_PREF_EN : UI_LANG_PREF_ZH);
        for (unsigned mode=RADIO_VFO; mode<=RADIO_MEMORY_M17; ++mode) {
            view.mode = mode;
            for (unsigned i=0; i<menu_item_count(mode); ++i) {
                lcd_begin();
                draw_menu(i,mode,APRS_POSITION);
            }
            for (unsigned i=0; i<program_item_count(mode,MDC_ID); ++i) {
                lcd_begin();
                draw_program(i,mode,MDC_ID,NULL);
                if (!i) {
                    if (radio_is_hf(mode)) {
                        CHECK(!strstr(lines[16],TR(STR_SIGNALING)) && !strstr(lines[32],TR(STR_SIGNALING))
                              && !strstr(lines[48],TR(STR_SIGNALING)));
                    } else {
                        unsigned y = mode==RADIO_VFO ? 48 : 32;
                        CHECK(strstr(lines[y],TR(STR_SIGNALING)) && strstr(lines[y],"MDC1200"));
                    }
                }
            }
            if (mode==RADIO_MEMORY_FM) {
                CHECK(program_item_count(mode,APRS_POSITION)==3);
                lcd_begin();
                draw_program(0,mode,APRS_POSITION,NULL);
                CHECK(strstr(lines[0],TR(STR_PROGRAM_APRS)) && strstr(lines[32],TR(STR_DATA_MODE)));
            }
            lcd_begin();
            draw_details(&view);
            if (mode > RADIO_MEMORY_YSF) {
                StreamEditor editor = {0};
                DvSettings *dv = &view.memory_dmr.channel.dv;
                *dv = (DvSettings){0};
                if (mode==RADIO_MEMORY_DSTAR || mode==RADIO_MEMORY_M17) {
                    memcpy(dv->ur,"N0TEST",7);
                    view.channel.stock.dv = *dv;
                    if (mode==RADIO_MEMORY_M17) handle_stream_editor(&view, &editor, KEY_DOWN);
                    handle_stream_editor(&view, &editor, KEY_MENU);
                    handle_stream_editor(&view, &editor, KEY_UP);
                    handle_stream_editor(&view, &editor, KEY_MENU);
                    CHECK(!strcmp(dv->ur,mode==RADIO_MEMORY_M17?"@ALL":"CQCQCQ"));
                } else {
                    handle_stream_editor(&view, &editor, KEY_3);
                    handle_stream_editor(&view, &editor, KEY_2);
                    handle_stream_editor(&view, &editor, KEY_MENU);
                    CHECK(dv->access==32);
                    for (unsigned i=0; i<4; ++i) handle_stream_editor(&view, &editor, KEY_9);
                    handle_stream_editor(&view, &editor, KEY_MENU);
                    CHECK(editor.editing && dv->access==32);
                    handle_stream_editor(&view, &editor, KEY_BACK);
                    handle_stream_editor(&view, &editor, KEY_DOWN);
                    handle_stream_editor(&view, &editor, KEY_8);
                    handle_stream_editor(&view, &editor, KEY_MENU);
                    CHECK(dv->target==8);
                }
                lcd_begin();
                draw_stream_options(&view, &editor);
                continue;
            }
            if (mode == RADIO_MEMORY_YSF) {
                StreamEditor editor = {0};
                handle_stream_editor(&view, &editor, KEY_9);
                handle_stream_editor(&view, &editor, KEY_9);
                lcd_begin();
                draw_stream_options(&view, &editor);
                CHECK(strstr(lines[16], "<99>"));
                handle_stream_editor(&view, &editor, KEY_MENU);
                CHECK(view.memory_dmr.channel.ysf.rx_dg == 99);
                continue;
            }
            bool digital = radio_is_dmr(mode);
            if (mode == RADIO_MEMORY_DMR) {
                static const FmStatus fm;
                static const DmrStatus dmr = {.phase=DMR_LISTENING};
                HomeViewState state = {.dmr=&dmr, .fm=&fm, .entry="", .reply=true};
                lcd_begin();
                draw_home(&view,&state);
                CHECK(strstr(lines[49],"16777214"));
            }
            for (unsigned i=mode==RADIO_MEMORY_FM; i<(digital ? DMR_EDIT_COUNT : FM_EDIT_COUNT); ++i) {
                FmEditor e = {.cursor=i};
                lcd_begin();
                if (digital) draw_dmr_options(&view,&e);
                else draw_fm_options(&view,&e);
                CHECK(focus_y && lines[focus_y][0]);
                if (mode==RADIO_MEMORY_DMR && i==DMR_EDIT_PRESET) continue;
                if (digital) handle_dmr_editor(&e,&view,KEY_MENU);
                else handle_fm_editor(&e,&view,KEY_MENU);
                lcd_begin();
                if (digital) draw_dmr_options(&view,&e);
                else draw_fm_options(&view,&e);
                CHECK((input_frame && caret) || (selected_y && selected_y==focus_y));
                if (digital && i==DMR_EDIT_TARGET) {
                    handle_dmr_editor(&e,&view,KEY_1);
                    lcd_begin();
                    draw_dmr_options(&view,&e);
                    CHECK(input_frame && caret && !strcmp(lines[24],"1"));
                }
            }
        }
        view.mode = RADIO_MEMORY_FM;
        for (unsigned section=0; section<3; ++section) {
            const char *notice = NULL;
            packet_menu_open(PROGRAM);
            for (unsigned i=0; i<section; ++i) packet_menu_key(&view,KEY_DOWN,&notice);
            lcd_begin();
            draw_packets(&view,NULL);
            CHECK(focus_y==16*(section+1) && selected_y==16);
            CHECK(!strcmp(lines[16],TR(STR_NONE)) && !strcmp(lines[32],"MDC1200") && !strcmp(lines[48],"APRS"));
            packet_menu_key(&view,KEY_MENU,&notice);
            lcd_begin();
            draw_packets(&view,notice);
            CHECK(focus_y==(section ? 16 : 32));
        }
        for (unsigned i=0; i<TOOL_COUNT; ++i) {
            lcd_begin();
            draw_tools(i,true,NULL);
            if (i == TOOL_CPS) CHECK(!strcmp(lines[focus_y], TR(STR_PC_PROGRAMMING)));
        }
        for (unsigned i=0; i<DISPLAY_COUNT; ++i) {
            DisplaySettings d = {.cursor=i, .values={UI_LANG_PREF_EN,4,0,50,63}};
            lcd_begin();
            draw_display_options(&d,NULL);
            handle_display_options(&d,KEY_MENU);
            lcd_begin();
            draw_display_options(&d,NULL);
            CHECK(selected_y && selected_y==focus_y);
        }
    }
    ui_i18n_init(false,UI_LANG_PREF_AUTO);
    lcd_begin();
}

void board_init(void)
{
    check_menu_layouts();
    memset(draft, 0xff, sizeof draft);
    unsigned crc = packet_crc(resume_record,14,0xffff);
    resume_record[14] = crc;
    resume_record[15] = crc >> 8;
    memset(power_flash, 0xff, sizeof power_flash);
    memset(written_channel, 0xff, sizeof written_channel);
    swd_pins = true;
    xTaskCreateStatic(check_ui, "UICheck", sizeof check_stack / sizeof check_stack[0],
                      NULL, 1, check_stack, &check_task);
}

uint32_t board_keys(void) { return keys; }
bool board_device_uid(uint32_t words[3])
{
    memcpy(words, (uint32_t[]){0x04030201, 0x08070605, 0x0c0b0a09}, 12);
    return true;
}
bool board_ptt_pressed(void) { return !cps_active && (keys & KEY_PTT) != 0; }
bool board_battery_mv(uint32_t *mv)
{
    ++battery_samples;
    if (supply_voltage) {
        *mv = 7800;
    }
    return supply_voltage;
}
void board_tx_band(bool uhf) { CHECK(supply_voltage && !uhf); }
void board_backlight(uint8_t level) { (void)level; }
void board_bk_bus_enable(void) {}
void board_bk_write(uint8_t reg, uint16_t value) { rf[reg] = value; }
uint16_t board_bk_read(uint8_t reg)
{
    if (bk_conflict && powered && (reg==0x38 || reg==0x39)) {
        ++bad_bk_reads;
        return 0;
    }
    if (reg == 0x02) {
        uint16_t flags = radio_irq;
        radio_irq = 0;
        return flags;
    }
    if (reg == 0x0c) {
        ++detector_reads;
        return detector | (radio_irq ? 1u : 0u);
    }
    return reg == 0x67 ? 160 : rf[reg];
}
void board_route_analog(void) { analog_route = true; }
void board_route_digital(void) { analog_route = false; }
void board_dmr_speaker(bool enabled) { dmr_audio = enabled; }
void board_speaker_mute(bool muted) { (void)muted; }
void board_hf_prepare(void) {}
void board_hf_flush(void) { reply_at = reply_size; }
BoardUartStats board_hf_uart_stats(void)
{
    return (BoardUartStats){.overrun = hf_losses, .peak = 13};
}
uint32_t board_hf_dropped(void) { return hf_losses; }

static void reply(uint8_t command, uint8_t status)
{
    queue_hf_reply(command, status, NULL, 0);
}

void board_hf_power(bool on)
{
    powered = on;
    if (on) {
        ++power_ons;
        if (reply_to_hf) {
            reply(0x1a, 0);
        }
    }
}

bool board_hf_read(uint8_t *byte)
{
    if (reply_at == reply_size) {
        return false;
    }
    *byte = hf_reply[reply_at++];
    return true;
}

bool board_hf_write(const uint8_t *bytes, size_t size)
{
    if (size == 5) {
        CHECK(powered && cps_active && bridge == BRIDGE_OFF);
        CHECK(!memcmp(bytes, (uint8_t[]){1, 0xe0, 0xfc, 1, 0}, 5));
        ++loader_requests;
        static const uint8_t ack[] = {0xff, 4, 14, 5, 1, 0xe0, 0xfc, 1, 0};
        memcpy(hf_reply, ack, sizeof ack);
        reply_at = 0;
        reply_size = sizeof ack;
        if (!loader_online) hf_reply[sizeof ack-1] = 1;
        return true;
    }
    CHECK(bridge == BRIDGE_OFF);
    CHECK(powered && size >= HF6853_FRAME_OVERHEAD);
    if (bytes[1] == HF_CMD_APRS_RX) {
        CHECK(hf_aprs_build && size==(hf_aprs_version==16 ? 24u : 15u) && !analog_route);
        memcpy(hf_aprs_token,bytes+8,2);
        ++hf_aprs_configs;
        queue_hf_reply(HF_CMD_APRS_RX,hf_aprs_reject,hf_aprs_token,2);
        return true;
    }
    if (bytes[1]==HF_CMD_APRS_SEND || bytes[1]==HF_CMD_APRS_CANCEL) {
        CHECK(hf_aprs_version==16 && !analog_route && !afsk_active && !memcmp(bytes+8,hf_aprs_token,2));
        if (bytes[1]==HF_CMD_APRS_SEND) {
            CHECK(size>=28 && size<=119 && bytes[10]==0x82 && bytes[11]==0xa0);
            ++hf_aprs_keys;
        } else {
            CHECK(size==11);
            ++hf_aprs_cancels;
        }
        if (!hf_aprs_drop) queue_hf_reply(bytes[1],hf_aprs_reject,hf_aprs_token,2);
        return true;
    }
    if (dv_index && bytes[1]>=dv_commands[dv_index] && bytes[1]<=dv_commands[dv_index]+3) {
        const uint8_t *p = bytes+HF6853_HEADER_SIZE;
        unsigned op = bytes[1]-dv_commands[dv_index];
        if (!op) {
            CHECK(size==HF6853_FRAME_OVERHEAD+(dv_index<3?22:dv_index==3?30:32));
            memcpy(ysf_token,p,2);
            ++dv_configs;
        } else {
            CHECK(size==HF6853_FRAME_OVERHEAD+2 && !memcmp(ysf_token,p,2));
            if (op==1) ++dv_keys;
        }
        queue_hf_reply(bytes[1],0,ysf_token,2);
        return true;
    }
    if (bytes[1] >= HF_CMD_YSF_CONFIG && bytes[1] <= HF_CMD_YSF_RELEASE) {
        CHECK(ysf_supported);
        const uint8_t *p = bytes + HF6853_HEADER_SIZE;
        if (bytes[1] == HF_CMD_YSF_CONFIG) {
            CHECK(size == HF6853_FRAME_OVERHEAD + (ysf_tx ? HF_YSF_CONFIG_WITH_ID : HF_YSF_CONFIG_SIZE));
            CHECK(stock_le32(p + 2) == 14550000);
            if (ysf_tx) CHECK(!memcmp(p + HF_YSF_RADIO_ID, "M6W7P", HF_YSF_RADIO_ID_SIZE));
            CHECK(p[6] == 17 && p[7] == 99 && p[8] == ysf_tx && !memcmp(p + 12, "BG1ABC    ", 10));
            memcpy(ysf_token, p, 2);
            ++ysf_configs;
        } else {
            CHECK(size == HF6853_FRAME_OVERHEAD + 2 && !memcmp(p, ysf_token, 2));
            if (bytes[1] == HF_CMD_YSF_KEY) ++ysf_keys;
            else if (ysf_drop_release) return true;
        }
        queue_hf_reply(bytes[1], ysf_deny ? HF_YSF_KEY_DENIED : 0, ysf_token, 2);
        return true;
    }
    if (bytes[1] == 6) {
        CHECK(supply_voltage && hf_frequency_hz == 145500000u);
        return true; /* The test supplies delayed call events. */
    }
    if (bytes[1] == 0x42) {
        ++leave_commands;
        if (drop_leave_ack) {
            drop_leave_ack = false;
            return true;
        }
    }
    if (bytes[1] == 0x82) {
        CHECK(size == HF6853_FRAME_OVERHEAD + 20u);
        hf_power = bytes[8 + 17];
        hf_frequency_hz = (uint32_t)bytes[11] << 24 | (uint32_t)bytes[12] << 16 |
                          (uint32_t)bytes[13] << 8 | bytes[14];
        if (drop_next_profile_ack) {
            drop_next_profile_ack = false;
            return true;
        }
    }
    if (bytes[1] == HF6853_RUNTIME_PA_BIAS) {
        CHECK(bytes[7] == 5 && hf_power == 0 && hf_frequency_hz == 438500000u);
        CHECK(memcmp(bytes + 8, (const uint8_t[]){1, 1, 1, 1, 1}, 5) == 0);
        ++hf_bias_writes;
    }
    if (bytes[1] == HF_CMD_VERSION) {
        ++version_requests;
        if (drop_version_reply) return true;
        if (hf_aprs_build) {
            queue_hf_reply(HF_CMD_VERSION,0,hf_aprs_version==16 ? multi_version : (const uint8_t[]){2,0,1,15,'Y','S','F','4'},8);
            return true;
        }
        if (dv_index) {
            queue_hf_reply(HF_CMD_VERSION,0,multi_version,8);
            return true;
        }
        queue_hf_reply(HF_CMD_VERSION, 0, (const uint8_t[]){2,0,0,0,'Y','S','F',ysf_tx ? '3' : '1'}, ysf_supported ? 8 : 4);
        return true;
    }
    reply(bytes[1], bytes[1] == 0x82 && reject_profile ? 1 : 0);
    return true;
}

bool board_flash_id(uint8_t id[3])
{
    memcpy(id, (uint8_t[]){0xef, 0x40, 0x19}, 3);
    return true;
}

bool board_flash_read(const uint8_t id[3], uint32_t address, uint8_t *bytes, size_t size)
{
    (void)id;
    if (fault_reads && address == fault_address) {
        --fault_reads;
        return false;
    }
    static const uint8_t config[DMR_SETTINGS_SIZE] = {[12] = 0xcd, 0xab, [0xe9] = 5, [0x102] = 7, [0x180] = 1};
    static const uint8_t vfo_a[STOCK_RECORD_SIZE] = {0x40,0,0,0,0,0xf0,0x03,0xde,0,0xf0,0x03,0xde,0};
    static const uint8_t vfo_b[STOCK_RECORD_SIZE] = {0x40,0,0,0,0,0x10,0x19,0x9d,2,0x10,0x19,0x9d,2};
    static const uint8_t preset[SMS_RECORD_SIZE] = {[SMS_BODY_OFFSET] = 'T', 'E', 'S', 'T'};
    memset(bytes, 0xff, size);
    if (address >= RESUME_BASE && address + size <= RESUME_END) {
        if (address == RESUME_BASE + resume_writes * RESUME_BYTES) memcpy(bytes,resume_record,RESUME_BYTES);
    } else if (address == 0 && size == FM_CAL_HEADER_SIZE) {
        memcpy(bytes, fm_factory_calibration.header, size);
        bytes[0] = 0x9a;
    } else if ((address == FM_CAL_HEADER_SIZE || address == FM_CAL_HEADER_SIZE + FM_CAL_ROW_SIZE) &&
               size == FM_CAL_ROW_SIZE) {
        unsigned band = (address - FM_CAL_HEADER_SIZE) / FM_CAL_ROW_SIZE;
        memcpy(bytes, fm_factory_calibration.row[band], size);
        bytes[3] = 0x80;
        bytes[4] = 0x30;
        if (band == FM_VHF) bytes[FM_CAL_PA_LOW+1] = 28;
        bytes[34] = 20;
    } else if (address == MODES_ADDRESS && size == MODES_SIZE) {
        memcpy(bytes+MODES_LOG,mode_flash,4);
    } else if (address == MODES_ADDRESS+MODES_LOG && size == 4) {
        memcpy(bytes,mode_flash,4);
    } else if (address >= POWER_ADDRESS && address + size <= POWER_ADDRESS + POWER_SIZE) {
        if (address == POWER_ADDRESS && size == POWER_SIZE)
            memcpy(bytes + POWER_LOG, power_flash, sizeof power_flash);
        else {
            CHECK(address >= POWER_ADDRESS + POWER_LOG &&
                  address + size <= POWER_ADDRESS + POWER_LOG + sizeof power_flash);
            memcpy(bytes, power_flash + (address - POWER_ADDRESS - POWER_LOG), size);
        }
    } else if (address == MDC_STORE_ADDRESS && size == MDC_STORE_SIZE) {
        /* Enable only FM0007. */
        memcpy(bytes, (uint8_t[MDC_STORE_SIZE]){'U','V','4','M',1,255,0x40}, size);
        uint16_t crc = packet_crc(bytes, size-2, 0xffff);
        bytes[size-2] = crc;
        bytes[size-1] = crc >> 8;
    } else if (address == 0x2000 && size == sizeof config) {
        memcpy(bytes, config, size);
    } else if (address == 0x20d60c && size == 28) {
        bytes[2] = 0xfc;
        bytes[3] = 0x03;
    } else if (address == STOCK_VFO_BASE || address == STOCK_VFO_BASE + STOCK_RECORD_SIZE) {
        CHECK(size == STOCK_RECORD_SIZE);
        memcpy(bytes, address == STOCK_VFO_BASE ? vfo_a : vfo_b, size);
    } else if (address == STOCK_STATE_BASE) {
        CHECK(size == STOCK_STATE_SIZE);
        memcpy(bytes, (const uint8_t[STOCK_STATE_SIZE]){
            [1] = 1, [5] = 10, [6] = 1, [0x15] = 2, [0x18] = 0xff, [0x1f] = 2, [0x21] = 1
        }, size);
    } else if (address == STOCK_ZONE_BASE) {
        CHECK(size == STOCK_ZONE_SIZE);
        memcpy(bytes, (const uint8_t[]){3,0,6,0}, 4);
        memcpy(bytes + 4, "测试区域", sizeof "测试区域");
        memcpy(bytes + 20, (const uint8_t[]){5,0,6,0,3,0}, 6);
    } else if (address >= STOCK_CHANNEL_BASE + (STOCK_CHANNEL_COUNT - 1u) * STOCK_RECORD_SIZE &&
               address + size <= STOCK_CHANNEL_BASE + STOCK_CHANNEL_COUNT * STOCK_RECORD_SIZE) {
        uint32_t offset = address - (STOCK_CHANNEL_BASE + (STOCK_CHANNEL_COUNT - 1u) * STOCK_RECORD_SIZE);
        memcpy(bytes, written_channel + offset, size);
    } else if (address >= STOCK_CHANNEL_BASE && address <= STOCK_CHANNEL_BASE + 8 * STOCK_RECORD_SIZE) {
        unsigned slot = (address - STOCK_CHANNEL_BASE) / STOCK_RECORD_SIZE;
        CHECK(size == STOCK_RECORD_SIZE);
        if (slot != 4) {
            memcpy(bytes, vfo_b, size);
            if (hf_aprs_build && slot == 5) {
                uint32_t simplex = 14464000;
                memcpy(bytes+5, &simplex, 4);
                memcpy(bytes+9, &simplex, 4);
            }
            bytes[0] = slot == 2 ? 0x20 : slot >= 5 ? 0x40 : 0;
            bytes[3] = slot == 3 ? 0x80 : 0;
            bytes[4] = slot == 8 ? 0x10 : 0;
            bytes[17] = slot == 0 ? 1 : 0;
            bytes[20] = slot == 1 ? 1 : 0;
            if (slot != 6) {
                memcpy(bytes + 0x20, "上海BR4AD", sizeof "上海BR4AD");
            }
        }
    } else if (ysf_fixture && address == STOCK_CHANNEL_BASE + 43u * STOCK_RECORD_SIZE) {
        CHECK(size == STOCK_RECORD_SIZE);
        memcpy(bytes, vfo_a, size);
        bytes[0] = 0x80;
        bytes[2] = 6;
        if (dv_index) {
            bytes[1]=0xd0+dv_index;
            if (dv_index<3) {
                bytes[13]=7;
                bytes[15]=1;
                bytes[19]=9;
            } else if (dv_index==3) memcpy(bytes+13,"N0TEST  CQCQCQ  ",16);
            else {
                bytes[3]=7;
                bytes[4]=' ';
                memcpy(bytes+13,"N0TEST   @ALL    ",17);
            }
        } else {
            memcpy(bytes + 13, (uint8_t[]){'Y','S','F',1,17,99}, 6);
            memcpy(bytes + 19, "BG1ABC    ", 10);
        }
        unsigned crc = packet_crc(bytes, 30, 0xffff);
        bytes[30] = crc;
        bytes[31] = crc >> 8;
        memcpy(bytes + 32, "DN TEST", 7);
    } else if (address == STOCK_CHANNEL_BASE + 42u * STOCK_RECORD_SIZE) {
        CHECK(size == STOCK_RECORD_SIZE);
        memcpy(bytes, vfo_a, size);
        bytes[0] = 0;
        /* Split channel 43. RX 145.500 MHz, TX 144.900 MHz. */
        uint32_t uplink = 14490000;
        memcpy(bytes + 9, &uplink, sizeof uplink);
        memcpy(bytes + 0x20, "测试数字", sizeof "测试数字");
    } else if (address == 0x5e000) {
        CHECK(size == 21);
        memcpy(bytes, (const uint8_t[21]){1,0x91}, size);
        memcpy(bytes + 5, "中继测试", sizeof "中继测试");
    } else if (address == 0x126000 || address == 0x126020) {
        CHECK(size == 32);
        memcpy(bytes, (const uint8_t[32]){1, 1, 0x34, 0x12, 0, 0, 0x01, 0x60, 0x04}, size);
    } else if (address == SMS_PRESET_BASE) {
        memcpy(bytes, preset, size);
    } else if (address == SMS_DRAFT_BASE) {
        memcpy(bytes, draft, size);
    }
    return true;
}

bool board_flash_program_page(const uint8_t id[3], uint32_t address, const uint8_t *bytes, size_t size)
{
    (void)id;
    if (address >= RESUME_BASE && address < RESUME_END) {
        CHECK(size == RESUME_BYTES && address == RESUME_BASE + (resume_writes+1)*RESUME_BYTES);
        CHECK(!memcmp(bytes,"CH1",3) && stock_le16(bytes+14) == packet_crc(bytes,14,0xffff));
        memcpy(resume_record,bytes,size);
        ++resume_writes;
        return true;
    }
    if (address == MODES_ADDRESS+MODES_LOG && size==4) {
        CHECK(stock_le32(mode_flash)==UINT32_MAX);
        memcpy(mode_flash,bytes,4);
        return true;
    }
    if (address >= POWER_ADDRESS + POWER_LOG && address + size <= POWER_ADDRESS + POWER_SIZE) {
        CHECK(size == 4 && !(address % 4));
        CHECK(address + size <= POWER_ADDRESS + POWER_LOG + sizeof power_flash);
        uint8_t *dest = power_flash + (address - POWER_ADDRESS - POWER_LOG);
        CHECK(stock_le32(dest) == UINT32_MAX);
        memcpy(dest, bytes, size);
        return true;
    }
    uint32_t new_slot = STOCK_CHANNEL_BASE + (STOCK_CHANNEL_COUNT - 1u) * STOCK_RECORD_SIZE;
    if (address >= new_slot && address + size <= new_slot + sizeof written_channel) {
        uint8_t *out = written_channel + address - new_slot;
        for (size_t i = 0; i < size; ++i) {
            CHECK((out[i] & bytes[i]) == bytes[i]);
            out[i] &= bytes[i];
        }
        return true;
    }
    ++flash_writes;
    CHECK(address >= SMS_DRAFT_BASE && address + size <= SMS_DRAFT_BASE + SMS_RECORD_SIZE);
    if (flash_locked) {
        return false;
    }
    memcpy(draft + address - SMS_DRAFT_BASE, bytes, size);
    return true;
}

bool board_flash_erase_sector(const uint8_t id[3], uint32_t address)
{
    (void)id;
    (void)address;
    CHECK(false);
    return false;
}

void board_uart_bridge(BoardBridgeMode mode)
{
    CHECK(cps_active && !dmr_audio && (mode == BRIDGE_OFF || !powered));
    bridge = mode;
    bridge_phase = BRIDGE_WAITING;
}
BoardBridgePhase board_bridge_phase(void) { return bridge_phase; }
bool board_bridge_close(uint32_t count, BoardBridgePhase phase)
{
    if (count != bridge_host_count || phase != bridge_phase) return false;
    board_uart_bridge(BRIDGE_OFF);
    return true;
}
void board_service_uart_enable(bool enabled)
{
    if (enabled) {
        CHECK(!analog_route && (rf[0x36] >> 10) == 0);
    }
    cps_active = enabled;
}
bool board_status_write(const uint8_t *bytes, size_t size)
{
    CHECK(!cps_active && size > 2 && size < sizeof status_line);
    CHECK(bytes[size - 2] == '\r' && bytes[size - 1] == '\n');
    memcpy(status_line, bytes, size);
    status_line[size] = '\0';
    ++status_writes;
    return true;
}
bool board_service_uart_read(uint8_t *byte)
{
    if (!serial_input || !*serial_input) {
        return false;
    }
    *byte = (uint8_t)*serial_input++;
    return true;
}
bool board_service_uart_write(const uint8_t *bytes, size_t size)
{
    size_t current = strlen(serial_output);
    CHECK(cps_active && current + size < sizeof serial_output);
    memcpy(serial_output + current, bytes, size);
    serial_output[current + size] = '\0';
    return true;
}
uint32_t board_service_rx_count(void) { return bridge_host_count; }
BoardUartStats board_service_uart_stats(void) { return (BoardUartStats){0}; }
uint32_t board_service_rx_dropped(void) { return serial_losses; }
void board_service_rx_flush(void) { serial_input = NULL; }
void board_swd_enable(bool enabled) { swd_pins = enabled; }
bool board_swd_attached(void) { return debugger_attached; }
uint32_t board_boot_elapsed_ms(void) { return 0; }
const char *board_led_pins(void)
{
    return swd_pins ? "SWD" : led == BOARD_LED_TX ? "PA13" : led == BOARD_LED_RX ? "PA14" : "OFF";
}
void board_radio_led(BoardRadioLed state) { led = swd_pins ? BOARD_LED_OFF : state; }
void lcd_init(uint8_t contrast_setting) { CHECK(contrast_setting == 8); }
void lcd_set_contrast(uint8_t contrast_setting) { CHECK(contrast_setting == 5); }
void lcd_set_font_reader(LcdFontRead reader) { font_attached = reader != NULL; }
static unsigned menu_pixels, left_arrow, right_arrow;
void lcd_begin(void)
{
    selected_y = focus_y = 0;
    input_frame = caret = false;
    menu_pixels = left_arrow = right_arrow = 0;
    memset(lines, 0, sizeof lines);
    memset(text_pixels, 0, sizeof text_pixels);
    memset(home_icons, 0, sizeof home_icons);
    power_glyph = 0;
    large_frequency[0] = '\0';
    channel_title[0] = '\0';
}
void lcd_present(void)
{
    if (stall_next_frame) {
        stall_next_frame = false;
        frame_stalled = true;
        TickType_t start = xTaskGetTickCount();
        while (xTaskGetTickCount() - start < pdMS_TO_TICKS(600)) {
            __asm volatile("nop");
        }
        frame_stalled = false;
    }
}
void lcd_rect(unsigned x, unsigned y, unsigned w, unsigned h)
{
    if (x == 5 && w == 3 && h == 3) selected_y = y - 6;
    if (w == 126 && h == 1 && y == 16) input_frame = true;
    if (w == 1 && h == 12) caret = true;
    if (w == 1 && h == 1 && x >= 52 && x < 76 && y >= 19 && y < 43) ++menu_pixels;
    if (w == 2 && h == 1 && y >= 26 && y < 36) {
        if (x >= 12 && x <= 16) ++left_arrow;
        if (x >= 110 && x <= 114) ++right_arrow;
    }
    static const unsigned starts[][2] = {{2, 53}, {92, 4}, {100, 4}};
    if (w != 1 || h != 1) {
        return;
    }
    for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; ++i) {
        unsigned dx = x - starts[i][0];
        unsigned dy = y - starts[i][1];
        if (dx < 8 && dy < 8) {
            home_icons[i][dy] |= (uint8_t)(0x80u >> dx);
        }
    }
}
void lcd_invert_rect(unsigned x, unsigned y, unsigned w, unsigned h)
{
    bool side_badge = x == 1 && w == 9 && (y == 33 || y == 34) && h == 13;
    bool power_badge = x == 84 && w == 7 && y == 1 && h == 13;
    bool call_header = x == 0 && y == 0 && w == 128 && h == 15;
    bool popup_header = x == 0 && y == 16 && w == 128 && h == 15;
    bool dial_badge = x == 1 && y == 0 && w <= 40 && h == 15;
    CHECK(side_badge || power_badge || call_header || popup_header || dial_badge);
}
void lcd_highlight(unsigned y) { CHECK(y < 64); focus_y = y; }

unsigned lcd_text_width(const char *label)
{
    unsigned w = 0;
    for (const uint8_t *p = (const uint8_t *)label; *p;) {
        if (*p >= 0x81u && p[1] >= 0x40u) {
            w += 14u;
            p += 2;
        } else {
            w += 7u;
            ++p;
        }
    }
    return w;
}

void lcd_text(unsigned x, unsigned y, const char *label)
{
    if (x == 84 && y == 0) {
        CHECK(strlen(label) == 1 && strchr("HLU", label[0]));
        power_glyph = label[0];
        return;
    }
    CHECK(x < 128 && y < 64 && strlen(lines[y]) + strlen(label) < sizeof lines[y]);
    unsigned end = x + lcd_text_width(label);
    CHECK(end <= 128);
    for (unsigned col = x; col < end; ++col) {
        uint32_t bit = 1u << (col % 32);
        if (text_pixels[y][col / 32] & bit) {
            semihost(4, lines[y]);
            semihost(4, " overlaps ");
            semihost(4, label);
            semihost(4, "\n");
        }
        CHECK(!(text_pixels[y][col / 32] & bit));
        text_pixels[y][col / 32] |= bit;
    }
    strcat(lines[y], label);
}

void lcd_right_text(unsigned right_x, unsigned y, const char *label)
{
    unsigned width = lcd_text_width(label);
    lcd_text(width < right_x ? right_x - width : 0, y, label);
}

void lcd_frequency(unsigned x, unsigned y, const char *label)
{
    CHECK((x == 4 || x == 8) && (y == 14 || y == 16) && strlen(label) < sizeof large_frequency);
    strcpy(large_frequency, label);
}

void lcd_centered_text(unsigned y, unsigned height, const char *label)
{
    CHECK((y == 16 || y == 47 || y == 48 || y == 49) && (height == 15 || height == 16 || height == 32) && strlen(label) < sizeof channel_title);
    if (y == 47) CHECK(menu_pixels > 0 && left_arrow == 10 && right_arrow == 10);
    strcpy(channel_title, label);
}

void board_afsk_start(const uint8_t *tones, unsigned bits)
{
    CHECK(!afsk_active && bits && bits<=sizeof sent_bits.bytes*8);
    memcpy(sent_bits.bytes,tones,(bits+7)/8);
    sent_bits.bits=bits;
    afsk_active=true;
    afsk_done=false;
}
bool board_afsk_done(void) { return afsk_done; }
void board_afsk_stop(void) { CHECK(afsk_active); afsk_active=false; }

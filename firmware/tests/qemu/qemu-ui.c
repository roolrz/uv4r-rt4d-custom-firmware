#include "board.h"
#include "codeplug.h"
#include "dmr.h"
#include "fm.h"
#include "hf_trace.h"
#include "keypad.h"
#include "lcd.h"
#include "sms.h"
#include "ui.h"

#include "FreeRTOS.h"
#include "task.h"
#include <string.h>

unsigned int system_core_clock = 16000000u;
static StaticTask_t check_task;
static StackType_t check_stack[256];
static uint32_t keys;
static char lines[64][40];
static BoardRadioLed led;
static bool font_attached;
static bool supply_voltage;
static uint16_t detector = 2;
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
static bool powered;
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

enum { FRONT_GREEN = 0, FRONT_RED = 3, FRONT_FOUR_DOTS = 4 };
static unsigned front_contact;
static int front_column = -1;

static uint8_t front_rows(void)
{
    return front_contact == FRONT_FOUR_DOTS || front_column == (int)front_contact ? 1u : 0u;
}

static void front_drive(unsigned column, bool released)
{
    front_column = released ? -1 : (int)column;
}

static void front_delay(uint32_t us) { (void)us; }

static void tap_front(unsigned contact)
{
    front_contact = contact;
    tap(keypad_scan((KeypadIo){front_rows, front_drive, front_delay}));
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
    uint8_t direction = command == HF6853_RUNTIME_PA_BIAS ? 0 : 1;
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
    CHECK(dmr_audio && led == BOARD_LED_RX && strstr(lines[49], "接收") && strstr(lines[49], "00001234"));
    CHECK(home_icons[STATUS_ICON][4] == 0xff);
}

static void check_ui(void *argument)
{
    (void)argument;
    vTaskDelay(100);
    CHECK(power_ons == 1 && strcmp(lines[0], "A FM VFO") == 0 && font_attached);
    CHECK(strcmp(large_frequency, "145.50000") == 0);
    CHECK(strstr(lines[35], "7") && strstr(lines[35], "6.25 KHZ"));
    CHECK(strstr(status_line, "VFO SLOT=0 RX=145.50000 MHZ PAGE=HOME"));
    vTaskDelay(9650);
    CHECK(!powered && power_ons == 1 && analog_route && swd_pins && led == BOARD_LED_OFF);
    vTaskDelay(400);
    CHECK(!swd_pins && led == BOARD_LED_RX);
    CHECK(strcmp(lines[49], "接收") == 0 && home_icons[STATUS_ICON][4] == 0xff);
    tap(KEY_BACK);
    CHECK(strcmp(lines[0], "B FM0006") == 0);
    CHECK(strcmp(channel_title, "上海BR4AD") == 0 && !*large_frequency);
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "区域") == 0 && strcmp(lines[32], "测试区域") == 0);
    tap(KEY_BACK);
    tap(KEY_BACK);
    detector = 0;
    tap(KEY_STAR);
    vTaskDelay(260);
    CHECK(strcmp(lines[0], "B FM0007") == 0);
    CHECK(strcmp(channel_title, "未命名信道") == 0 && !*large_frequency);
    CHECK(home_icons[SCAN_ICON][2] == 0xff);
    detector = 2;
    tap(KEY_7);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "B FM0007") == 0);
    fault_address = STOCK_CHANNEL_BASE + 5 * STOCK_RECORD_SIZE;
    fault_reads = 2;
    tap(KEY_DOWN);
    CHECK(strcmp(lines[0], "B FM0006") == 0 && fault_reads == 0);
    fault_address = STOCK_CHANNEL_BASE + 6 * STOCK_RECORD_SIZE;
    fault_reads = 3;
    tap(KEY_UP);
    CHECK(strcmp(lines[0], "B FM0006") == 0 && strstr(lines[49], "读信道失败"));
    tap(KEY_UP);
    CHECK(strcmp(lines[0], "B FM0007") == 0);
    tap(KEY_AMBIGUOUS | KEY_DOWN | KEY_BACK);
    CHECK(strcmp(lines[0], "B FM0007") == 0);
    tap(KEY_AMBIGUOUS | KEY_MENU | KEY_UP);
    CHECK(strcmp(lines[0], "B FM0007") == 0);
    tap(KEY_5);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "B FM0007") == 0 && strstr(lines[49], "空信道"));
    tap(KEY_2);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "B FM0007") == 0 && strstr(lines[49], "信道配置不支持"));
    tap(KEY_9);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "B FM0007") == 0 && strstr(lines[49], "AM 解调待实现"));
    fault_address = 0x5e000;
    fault_reads = 3;
    tap(KEY_4);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "B FM0007") == 0 && strstr(lines[49], "读信道失败"));
    tap(KEY_8);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "B FM0008") == 0 && strstr(lines[49], "已切到全信道"));
    fault_address = STOCK_ZONE_BASE;
    fault_reads = 3;
    tap(KEY_HASH);
    CHECK(strcmp(lines[0], "B FM0008") == 0 && strstr(lines[49], "读区域失败"));
    tap(KEY_HASH);
    CHECK(strcmp(lines[0], "B FM0007") == 0);
    tap(KEY_HASH);
    CHECK(strcmp(lines[0], "B FM VFO") == 0);
    tap(KEY_HASH);
    CHECK(strcmp(lines[0], "B FM0007") == 0);
    tap(KEY_BACK);
    CHECK(strcmp(lines[0], "A FM VFO") == 0 && strcmp(large_frequency, "145.50000") == 0);
    tap(KEY_SIDE1);
    CHECK(strcmp(lines[49], "高功率") == 0 && power_glyph == 'H' && strcmp(large_frequency, "145.50000") == 0);
    tap(KEY_SIDE1);
    CHECK(strcmp(lines[49], "超低功率") == 0 && strcmp(lines[0], "A FM VFO") == 0 && power_glyph == 'U');
    tap(KEY_MENU);
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    for (unsigned i = 0; i < FM_EDIT_POWER; ++i) {
        tap(KEY_DOWN);
    }
    tap(KEY_MENU);
    CHECK(strcmp(lines[16], "超低功率") == 0 && strcmp(lines[32], "输出功率待实测") == 0);
    tap(KEY_UP);
    CHECK(strcmp(lines[16], "低功率") == 0);
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap(KEY_BACK);
    CHECK(strcmp(lines[0], "A FM VFO") == 0 && power_glyph == 'U');
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_MENU);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "超低档不能保存") == 0);
    tap(KEY_UP);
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
    CHECK(led == BOARD_LED_TX && strcmp(lines[49], "发射") == 0 && rf[0x36] == 0x50c0);
    CHECK(home_icons[STATUS_ICON][3] == 0xff && home_icons[STATUS_ICON][4] != 0xff);
    stall_display();
    keys = 0;
    vTaskDelay(30);
    CHECK(frame_stalled && led != BOARD_LED_TX && rf[0x36] == 0x0040);
    vTaskDelay(650);
    CHECK(led == BOARD_LED_RX && strcmp(lines[49], "接收") == 0);
    supply_voltage = false;
    tap(KEY_SIDE1);
    CHECK(strcmp(lines[49], "低功率") == 0 && strcmp(lines[0], "A FM VFO") == 0 && power_glyph == 'L');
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

    tap(KEY_MENU);
    CHECK(strcmp(lines[16], "信道列表") == 0 && analog_route);
    tap(KEY_MENU);
    CHECK(strstr(lines[0], "DMR") && strstr(lines[16], "0004") && strstr(lines[32], "0006"));
    CHECK(strstr(lines[32], "上海BR4AD") && strstr(lines[48], "0007未命名") && analog_route);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "A FM0006") == 0 && strcmp(channel_title, "上海BR4AD") == 0 && !*large_frequency && analog_route);
    tap(KEY_HASH);
    CHECK(strcmp(lines[0], "A FM VFO") == 0 && strcmp(large_frequency, "145.50625") == 0);
    tap(KEY_HASH);
    CHECK(strcmp(lines[0], "A FM0006") == 0);
    tap(KEY_STAR);
    CHECK(home_icons[SCAN_ICON][2] == 0xff);
    tap(KEY_SIDE1);
    CHECK(power_glyph == 'H' && home_icons[SCAN_ICON][2] == 0);
    tap(KEY_SIDE1);
    vTaskDelay(520);
    CHECK(strcmp(lines[0], "A FM0006") == 0 && power_glyph == 'U');
    tap(KEY_SIDE1);
    CHECK(power_glyph == 'L');

    reply_to_hf = true;
    reject_profile = true;
    tap(KEY_4);
    tap(KEY_MENU);
    vTaskDelay(950);
    CHECK(strstr(lines[0], "A DMR0004") && strcmp(lines[49], "按星键重试") == 0);
    CHECK(strcmp(channel_title, "上海BR4AD") == 0 && !*large_frequency);
    reject_profile = false;
    tap(KEY_STAR);
    vTaskDelay(1300);
    CHECK(strcmp(lines[49], "守候") == 0 && power_ons >= 3 && led == BOARD_LED_OFF);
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
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "数字功率") == 0 && strcmp(lines[16], "超低功率") == 0);
    tap(KEY_UP);
    tap(KEY_MENU);
    tap(KEY_BACK);
    tap(KEY_BACK);
    vTaskDelay(220);
    CHECK(power_glyph == 'L' && hf_power == 0 && hf_bias_writes == 2);
    tap_front(FRONT_GREEN);
    CHECK(strcmp(lines[0], "设定呼叫目标") == 0);
    tap_front(FRONT_RED);
    CHECK(strstr(lines[0], "A DMR0004"));
    tap_front(FRONT_FOUR_DOTS);
    CHECK(strcmp(lines[0], "菜单") == 0);
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap_front(FRONT_FOUR_DOTS);
    CHECK(strcmp(lines[0], "数字设置") == 0);
    tap(KEY_MENU);
    tap(KEY_4);
    tap(KEY_6);
    tap(KEY_0);
    tap(KEY_0);
    tap(KEY_1);
    tap(KEY_MENU);
    CHECK(strstr(lines[16], "00046001"));
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "联系人") == 0 && strcmp(lines[16], "中继测试") == 0);
    tap(KEY_BACK);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "通话记录") == 0 && strstr(lines[16], "00046001"));
    tap(KEY_BACK);
    tap(KEY_BACK);
    vTaskDelay(400);
    keys = KEY_PTT;
    vTaskDelay(200);
    keys = KEY_PTT | KEY_BACK;
    vTaskDelay(250);
    CHECK(strcmp(lines[0], "A DMR0004") == 0 && strcmp(lines[49], "守候") == 0);
    keys = 0;
    vTaskDelay(50);
    keys = KEY_PTT;
    vTaskDelay(250);
    CHECK(strcmp(lines[49], "禁止发射") == 0 && led == BOARD_LED_OFF);
    keys = 0;
    vTaskDelay(250);
    tap(KEY_UP);
    CHECK(strcmp(lines[0], "A FM0006") == 0);
    tap(KEY_HASH);
    CHECK(strcmp(lines[0], "A FM VFO") == 0);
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
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    for (unsigned i = 0; i < 4; ++i) {
        tap(KEY_DOWN);
    }
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_8);
    tap(KEY_8);
    tap(KEY_5);
    tap(KEY_MENU);
    CHECK(strstr(lines[32], "88.5") && rf[0x07] == 1827);
    tap(KEY_BACK);
    tap(KEY_BACK);

    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "工具") == 0);
    tap(KEY_MENU);
    CHECK(led == BOARD_LED_OFF);
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(cps_active && strcmp(lines[32], "等待连接") == 0);
    unsigned writes_before_cps = status_writes;
    vTaskDelay(1100);
    CHECK(status_writes == writes_before_cps);
    tap(KEY_BACK);
    CHECK(!cps_active && status_writes > writes_before_cps && strstr(status_line, "PAGE=TOOLS"));
    tap(KEY_BACK);

    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(strcmp(lines[0], "预设 1/1") == 0);
    tap(KEY_HASH);
    CHECK(strcmp(lines[48], "井键重试") == 0 && flash_writes == 1);
    tap(KEY_BACK | KEY_HASH);
    CHECK(strcmp(lines[0], "菜单") == 0 && flash_writes == 1);
    tap(KEY_MENU);
    CHECK(strcmp(lines[48], "井键重试") == 0);
    flash_locked = false;
    tap(KEY_HASH);
    CHECK(strcmp(lines[48], "SAVED TO DRAFTS") == 0 && flash_writes == 3);
    CHECK(draft[0] == SMS_DRAFT && memcmp(draft + SMS_BODY_OFFSET, "TEST", 4) == 0);
    tap(KEY_BACK);
    tap(KEY_DOWN);
    tap(KEY_DOWN);
    tap(KEY_MENU);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_UP);
    tap(KEY_MENU);
    CHECK(cps_active && strcmp(lines[0], "串口调试") == 0);
    CHECK(strstr(serial_output, "DM-UV4R CONSOLE 1"));
    command("help\r\n", "swd [status|on|off]");
    command("status\n", "RF=SERVICE-OFF");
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
    command("swd off\r", "SWD=OFF");
    CHECK(!swd_pins);
    command("channel show 6\r", "OK SLOT=6 ANALOG RX=");
    command("channel select 99999\r", "ERR slot range");
    command("vfo set 146.520001\r", "ERR frequency");
    command("vfo set 146.52000\r", "OK VFO updated");
    command("channel store 6\r", "ERR slot occupied");
    command("channel store 1024\r", "OK stock channel saved");
    StockChannel saved;
    CHECK(stock_channel_decode(&saved, written_channel) && saved.rx_10hz == 14652000u &&
          saved.tx_10hz == 14652000u);
    command("codeplug record 1024\r", "OK DATA=40");
    command("hf version\r", "ERR HF offline");
    command("hf on\r", "ERR select a DMR");
    command("channel select 4\r", "OK channel selected");
    command("hf clear\r", "OK trace cleared");
    command("hf on\r", "OK HF live RX only");
    vTaskDelay(160);
    CHECK(cps_active && radio_read_status().dmr.phase == DMR_LISTENING && hf_frequency_hz == 438500000u);
    command("status\r", "RF=LIVE-RX");
    command("hf trace\r", "TX 683E");
    CHECK(strstr(serial_output, "RX 6882") && strstr(serial_output, "OK LOST=0"));
    command("hf clear\r", "OK trace cleared");
    command("hf version\r", "OK queued");
    command("hf quality\r", "OK queued");
    command("hf trace\r", "TX 6825010195C800010110");
    CHECK(strstr(serial_output, "RX 6825") && strstr(serial_output, "TX 6805"));
    command("channel select 43\r", "OK channel selected");
    vTaskDelay(150);
    CHECK(hf_frequency_hz == 145500000u && radio_read_status().dmr.phase == DMR_LISTENING);
    command("hf clear\r", "OK trace cleared");
    command("hf restart\r", "OK queued");
    command("hf quality\r", "ERR HF offline or busy");
    vTaskDelay(1300);
    CHECK(cps_active && radio_read_status().dmr.phase == DMR_LISTENING);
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
    CHECK(!dmr_audio && radio_read_status().dmr.phase == DMR_IDLE);
    command("channel select 1024\r", "OK channel selected");
    command("exit\r", "OK bye");
    CHECK(!cps_active && strcmp(lines[0], "工具") == 0);
    for (unsigned i = 0; i < 5; ++i) {
        tap(KEY_UP);
    }
    tap(KEY_MENU);
    tap(KEY_BACK);
    tap(KEY_BACK);
    tap_front(FRONT_RED);
    tap(KEY_4);
    tap(KEY_MENU);
    vTaskDelay(220);
    CHECK(strstr(lines[0], "B DMR0004") && strcmp(lines[49], "守候") == 0);
    verify_dmr_call();
    keys = KEY_STAR;
    vTaskDelay(725);
    keys = 0;
    vTaskDelay(55);
    CHECK(home_icons[LOCK_ICON][0] == 0x3c && strstr(lines[49], "00001234"));
    keys = KEY_STAR;
    vTaskDelay(725);
    keys = 0;
    vTaskDelay(55);
    CHECK(home_icons[LOCK_ICON][0] == 0);

    /* The analog handoff still works when the module doesn't acknowledge 0x42. */
    unsigned boots_before_switch = power_ons;
    unsigned leaves_before_switch = leave_commands;
    drop_leave_ack = true;
    tap_front(FRONT_RED);
    vTaskDelay(120);
    CHECK(strstr(lines[0], "A FM1024") && !dmr_audio && analog_route);
    tap_front(FRONT_RED);
    vTaskDelay(220);
    CHECK(strstr(lines[0], "B DMR0004") && !analog_route && strcmp(lines[49], "守候") == 0);
    CHECK(power_ons == boots_before_switch && leave_commands == leaves_before_switch + 1u);
    verify_dmr_call();

    /* A/B between digital profiles keeps the module up and disposes of the old call. */
    tap_front(FRONT_RED);
    tap(KEY_4);
    tap(KEY_3);
    tap(KEY_MENU);
    vTaskDelay(220);
    CHECK(strstr(lines[0], "A DMR0043") && hf_frequency_hz == 145500000u && strcmp(lines[49], "守候") == 0);
    tap_front(FRONT_RED);
    vTaskDelay(220);
    verify_dmr_call();
    boots_before_switch = power_ons;
    leaves_before_switch = leave_commands;
    tap_front(FRONT_RED);
    vTaskDelay(220);
    CHECK(strstr(lines[0], "A DMR0043") && !dmr_audio && strcmp(lines[49], "守候") == 0);
    tap_front(FRONT_RED);
    vTaskDelay(220);
    CHECK(strstr(lines[0], "B DMR0004") && hf_frequency_hz == 438500000u && strcmp(lines[49], "守候") == 0);
    CHECK(power_ons == boots_before_switch && leave_commands == leaves_before_switch);
    verify_dmr_call();

    /* Losing a call-end frame must not leave the speaker stuck open. */
    uint32_t bad_before_loss = radio_read_status().hf_stats.invalid_frames;
    ++hf_losses;
    vTaskDelay(220);
    CHECK(radio_read_status().hf_stats.invalid_frames == bad_before_loss);
    CHECK(radio_read_status().hf_dropped == hf_losses);
    CHECK(!dmr_audio && led == BOARD_LED_OFF && radio_read_status().dmr.phase == DMR_LISTENING);
    CHECK(power_ons == boots_before_switch && hf_frequency_hz == 438500000u);
    verify_dmr_call();
    queue_hf_reply(6, 0x6c, NULL, 0);
    vTaskDelay(220);
    CHECK(!dmr_audio && power_ons == boots_before_switch && radio_read_status().dmr.phase == DMR_LISTENING);
    verify_dmr_call();

    tap_front(FRONT_RED);
    vTaskDelay(220);
    drop_next_profile_ack = true;
    tap_front(FRONT_RED);
    vTaskDelay(1600);
    CHECK(strstr(lines[0], "B DMR0004") && strcmp(lines[49], "守候") == 0);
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
    CHECK(strstr(lines[0], "A DMR0043") && !dmr_audio);
    semihost(4, "Radio, device and keypad scheduling under LCD load, DMR A/B, SWD, shell, CPS and SMS OK (mocked board)\n");
    semihost(0x20, (uint32_t[]){0x20026u, 0});
    radio_panic();
}

void board_init(void)
{
    memset(draft, 0xff, sizeof draft);
    memset(written_channel, 0xff, sizeof written_channel);
    swd_pins = true;
    xTaskCreateStatic(check_ui, "UICheck", sizeof check_stack / sizeof check_stack[0],
                      NULL, 1, check_stack, &check_task);
}

uint32_t board_keys(void) { return keys; }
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
uint16_t board_bk_read(uint8_t reg) { return reg == 0x0c ? detector : reg == 0x67 ? 160 : rf[reg]; }
void board_route_analog(void) { analog_route = true; }
void board_route_digital(void) { analog_route = false; }
void board_dmr_speaker(bool enabled) { dmr_audio = enabled; }
void board_speaker_mute(bool muted) { (void)muted; }
void board_hf_prepare(void) {}
void board_hf_flush(void) { reply_at = reply_size; }
BoardHfUartStats board_hf_uart_stats(void)
{
    return (BoardHfUartStats){.overrun = hf_losses, .peak = 13};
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
    CHECK(powered && size >= HF6853_FRAME_OVERHEAD && bytes[1] != 6);
    if (bytes[1] == 0x42) {
        ++leave_commands;
        if (drop_leave_ack) {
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
        CHECK(memcmp(bytes + 8, (const uint8_t[]){1, 1, 1, 1, 6}, 5) == 0);
        ++hf_bias_writes;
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
    if (address == 0 && size == FM_CAL_HEADER_SIZE) {
        memcpy(bytes, fm_factory_calibration.header, size);
        bytes[0] = 0x9a;
    } else if ((address == FM_CAL_HEADER_SIZE || address == FM_CAL_HEADER_SIZE + FM_CAL_ROW_SIZE) &&
               size == FM_CAL_ROW_SIZE) {
        unsigned band = (address - FM_CAL_HEADER_SIZE) / FM_CAL_ROW_SIZE;
        memcpy(bytes, fm_factory_calibration.row[band], size);
        bytes[3] = 0x80;
        bytes[4] = 0x30;
        bytes[34] = 20;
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
            [5] = 10, [6] = 1, [0x15] = 2, [0x18] = 0xff, [0x1f] = 2, [0x21] = 1
        }, size);
    } else if (address == STOCK_ZONE_BASE) {
        CHECK(size == STOCK_ZONE_SIZE);
        memcpy(bytes, (const uint8_t[]){3,0,5,0}, 4);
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
            bytes[0] = slot == 2 ? 0x20 : slot >= 5 ? 0x40 : 0;
            bytes[3] = slot == 3 ? 0x80 : 0;
            bytes[4] = slot == 8 ? 0x10 : 0;
            bytes[17] = slot == 0 ? 1 : 0;
            bytes[20] = slot == 1 ? 1 : 0;
            if (slot != 6) {
                memcpy(bytes + 0x20, "上海BR4AD", sizeof "上海BR4AD");
            }
        }
    } else if (address == STOCK_CHANNEL_BASE + 42u * STOCK_RECORD_SIZE) {
        CHECK(size == STOCK_RECORD_SIZE);
        memcpy(bytes, vfo_a, size);
        bytes[0] = 0;
        memcpy(bytes + 0x20, "测试数字", sizeof "测试数字");
    } else if (address == 0x5e000) {
        CHECK(size == 21);
        memcpy(bytes, (const uint8_t[21]){1,0x91}, size);
        memcpy(bytes + 5, "中继测试", sizeof "中继测试");
    } else if (address == 0x126000) {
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
uint32_t board_service_rx_dropped(void) { return serial_losses; }
void board_service_rx_flush(void) { serial_input = NULL; }
void board_swd_enable(bool enabled) { swd_pins = enabled; }
bool board_swd_attached(void) { return debugger_attached; }
uint32_t board_boot_elapsed_ms(void) { return 0; }
void board_radio_led(BoardRadioLed state) { led = swd_pins ? BOARD_LED_OFF : state; }
void lcd_init(uint8_t contrast_setting) { CHECK(contrast_setting == 8); }
void lcd_set_contrast(uint8_t contrast_setting) { CHECK(contrast_setting == 5); }
void lcd_set_font_reader(LcdFontRead reader) { font_attached = reader != NULL; }
void lcd_begin(void)
{
    memset(lines, 0, sizeof lines);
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
    static const unsigned starts[][2] = {{2, 53}, {70, 4}, {78, 4}};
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
    CHECK(x == 1 && y == 1 && w == 9 && h == 13);
}
void lcd_highlight(unsigned y) { CHECK(y < 64); }

void lcd_text(unsigned x, unsigned y, const char *label)
{
    if (x == 63 && y == 0) {
        CHECK(strlen(label) == 1 && strchr("HLU", label[0]));
        power_glyph = label[0];
        return;
    }
    CHECK(x < 128 && y < 64 && strlen(lines[y]) + strlen(label) < sizeof lines[y]);
    strcat(lines[y], label);
}

void lcd_frequency(unsigned x, unsigned y, const char *label)
{
    CHECK(x == 4 && (y == 14 || y == 16) && strlen(label) < sizeof large_frequency);
    strcpy(large_frequency, label);
}

void lcd_centered_text(unsigned y, unsigned height, const char *label)
{
    CHECK(y == 16 && height == 32 && strlen(label) < sizeof channel_title);
    strcpy(channel_title, label);
}

#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "dmr.h"
#include "fm_rx.h"
#include "bk4819.h"
#include "hf6853.h"
#include <string.h>

unsigned int system_core_clock = 16000000u;
static volatile unsigned worker_iterations;
static StaticTask_t worker_buffer;
static StaticTask_t check_buffer;
static StackType_t worker_stack[128];
static StackType_t check_stack[384];
static uint16_t bk_registers[128];
static bool bk_enabled;
static bool analog_route;
static bool speaker_muted;
static bool break_readback;
static unsigned bk_resets;
static bool fail_cold_tune;
static unsigned tunes_since_reset;
static bool ptt;
static bool selected_uhf;
static bool dmr_audio;
static bool modem_power;
static uint8_t sent_frame[138];
static size_t sent_size;

static void mock_power(bool enabled)
{
    modem_power = enabled;
}

static unsigned stop_count, leave_count;

static bool mock_write(const uint8_t *bytes, size_t size)
{
    configASSERT(size <= sizeof sent_frame);
    if (bytes[1] == 0x3e) ++stop_count;
    if (bytes[1] == 0x42) ++leave_count;
    memcpy(sent_frame, bytes, size);
    sent_size = size;
    return true;
}

static void modem_raw_event(Hf6853 *modem, uint8_t command, uint8_t direction, uint8_t status,
                            const uint8_t *payload, size_t length)
{
    uint8_t bytes[32];
    size_t size = hf6853_make_frame(bytes, sizeof bytes, command, direction, status, payload, length);
    configASSERT(size != 0);
    for (unsigned i = 0; i < size; ++i) {
        hf6853_receive(modem, bytes[i], xTaskGetTickCount());
    }
}

static void modem_event(Hf6853 *modem, uint8_t command, uint8_t status, const uint8_t *payload, size_t length)
{
    uint8_t direction = command == HF6853_RUNTIME_PA_BIAS ? 0 : 1;
    modem_raw_event(modem, command, direction, status, payload, length);
}

bool board_device_uid(uint32_t words[3]) { memset(words, 0x55, 12); return true; }
bool board_ptt_pressed(void)
{
    return ptt;
}

void board_tx_band(bool uhf)
{
    selected_uhf = uhf;
}

void board_dmr_speaker(bool enabled)
{
    dmr_audio = enabled;
}

void board_bk_bus_enable(void)
{
    bk_enabled = true;
}

void board_bk_write(uint8_t reg, uint16_t value)
{
    configASSERT(bk_enabled && reg < 128);
    configASSERT(reg != 0x30 || value == 0x0200 || value == 0xbff1 || value == 0xc1fe);
    if (reg == BK_REG_RESET && value == BK_RESET_ASSERT) {
        ++bk_resets;
        tunes_since_reset = 0;
    }
    if (reg == BK_REG_FREQ_HIGH) ++tunes_since_reset;
    bk_registers[reg] = value;
}

uint16_t board_bk_read(uint8_t reg)
{
    configASSERT(bk_enabled && reg < 128);
    if (fail_cold_tune && tunes_since_reset == 1 && reg == BK_REG_FREQ_HIGH)
        return bk_registers[reg] ^ 1u;
    return break_readback && reg == BK_REG_FREQ_LOW ? 0 : bk_registers[reg];
}

void board_route_analog(void)
{
    configASSERT(bk_enabled && speaker_muted);
    analog_route = true;
}

void board_route_digital(void)
{
    configASSERT(bk_enabled && speaker_muted);
    analog_route = false;
    bk_enabled = false;
}

void board_speaker_mute(bool muted)
{
    speaker_muted = muted;
}

static void semihost(uint32_t operation, const void *parameter)
{
    register uint32_t r0 __asm("r0") = operation;
    register const void *r1 __asm("r1") = parameter;
    __asm volatile("bkpt 0xab" : "+r"(r0) : "r"(r1) : "memory");
}

static void finish(uint32_t status)
{
    uint32_t exit_data[] = {0x20026u, status};
    semihost(4, status == 0 ? "FreeRTOS, DMR transactions, FM PTT and tone squelch OK (mocked radio)\n"
                            : "FreeRTOS smoke test failed\n");
    semihost(0x20, exit_data);
}

void radio_panic(void)
{
    finish(1);
    for (;;) {
    }
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task;
    (void)name;
    radio_panic();
}

static void worker(void *argument)
{
    (void)argument;
    for (;;) {
        ++worker_iterations;
        vTaskDelay(1);
    }
}

static void verify_fm_rx(void)
{
    FmReceiver receiver = {0};
    FmSettings settings = {.frequency_10hz = FM_DEFAULT_10HZ, .squelch = 3};
    /* Reproduce a persistent first-tune failure after every reset on CH19. */
    fail_cold_tune = true;
    settings.frequency_10hz = 40990000u;
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, true, false, false, false);
    configASSERT(!receiver.status.valid && speaker_muted && !receiver.status.transmitting);
    configASSERT((receiver.status.expected_10hz ^ receiver.status.readback_10hz) == 0x10000u);
    unsigned resets = bk_resets;
    vTaskDelay(41);
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, true, false, false, false);
    configASSERT(receiver.status.valid && bk_resets == resets && tunes_since_reset == 2);
    fail_cold_tune = false;
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, false, false, false, false);
    settings.frequency_10hz = FM_DEFAULT_10HZ;
    unsigned before = worker_iterations;
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, true, false, ptt, false);
    configASSERT(worker_iterations > before && receiver.status.valid && analog_route && speaker_muted);
    configASSERT((bk_registers[0x33] & 0x12) == 0x10 && bk_registers[0x43] == 0x3028);
    configASSERT(bk_registers[0x4d] == 0xa096 && bk_registers[0x4e] == 0x6f96);
    configASSERT(((uint32_t)bk_registers[0x39] << 16 | bk_registers[0x38]) == FM_DEFAULT_10HZ + 50u);

    bk_registers[0x0c] = 2;
    bk_registers[0x67] = 160;
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, true, false, ptt, false);
    configASSERT(speaker_muted);
    vTaskDelay(40);
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, true, false, ptt, false);
    configASSERT(receiver.status.carrier && receiver.status.rssi == 160 && !speaker_muted);
    configASSERT(bk_registers[0x48] == 0xb37f);
    bk_registers[0x0c] = 0;
    bk_registers[0x01] = 2;
    vTaskDelay(20);
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, true, true, ptt, false);
    configASSERT(!receiver.status.carrier && !speaker_muted);
    configASSERT(bk_registers[0x48] == 0xb37f);
    vTaskDelay(20);
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, true, false, ptt, false);
    configASSERT(!receiver.status.carrier && speaker_muted);
    vTaskDelay(20);
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, true, true, ptt, false);
    configASSERT(bk_registers[0x48] == 0xb37c);

    settings.frequency_10hz = 14550000;
    settings.narrow = true;
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, true, false, ptt, false);
    configASSERT(receiver.status.valid && bk_registers[0x43] == 0x4048 && (bk_registers[0x33] & 0x12) == 2);
    break_readback = true;
    ++settings.frequency_10hz;
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, true, true, ptt, false);
    configASSERT(!receiver.status.valid && speaker_muted);
    resets = bk_resets;
    vTaskDelay(41);
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, true, false, true, true);
    configASSERT(!receiver.status.valid && !receiver.status.transmitting && bk_resets == resets);
    break_readback = false;
    vTaskDelay(250);
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, true, false, ptt, false);
    configASSERT(receiver.status.valid && speaker_muted && bk_resets == resets + 1);
    fm_rx_update(&receiver, &fm_factory_calibration, &settings, false, false, ptt, false);
    configASSERT(!receiver.status.active && !analog_route && speaker_muted);
}

static void verify_fm_tx(void)
{
    FmCalibration calibration = fm_factory_calibration;
    calibration.from_flash = true;
    calibration.row[FM_UHF][3] = 0xe2;
    calibration.row[FM_UHF][4] = 0x34;
    calibration.row[FM_UHF][23] = 57;
    calibration.row[FM_UHF][39] = 23;
    FmReceiver receiver = {0};
    FmSettings settings = {.frequency_10hz = 43850000, .tx_10hz = 43512500, .squelch = 3,
                           .rx_tone = {.kind = TONE_CTCSS, .value = 885},
                           .tx_tone = {.kind = TONE_DCS, .value = 023}};
    break_readback = false;
    bk_registers[0x0c] = 2;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    configASSERT(bk_registers[0x51] == 0x9041 && bk_registers[0x07] == 1827);
    vTaskDelay(40);
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    configASSERT(speaker_muted && !receiver.status.carrier && receiver.status.rf_carrier);
    bk_registers[0x0c] = 0x0402;
    vTaskDelay(20);
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    configASSERT(!speaker_muted && receiver.status.carrier);
    ptt = true;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    configASSERT(receiver.status.transmitting && speaker_muted && selected_uhf);
    configASSERT(bk_registers[0x30] == 0xc1fe && bk_registers[0x36] == 0x5cff && bk_registers[0x51] == 0x802a);
    configASSERT(((uint32_t)bk_registers[0x39] << 16 | bk_registers[0x38]) == 43512550u);
    ptt = false;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    configASSERT(!receiver.status.transmitting && bk_registers[0x36] == 0x007f && bk_registers[0x51] == 0x9041);
    settings.power = FM_POWER_ULTRA_LOW;
    ptt = true;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    configASSERT(receiver.status.transmitting && bk_registers[0x36] == 0x5cc0);
    settings.power = FM_POWER_HIGH;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    configASSERT(!receiver.status.transmitting && bk_registers[0x36] == 0x0040);
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    configASSERT(!receiver.status.transmitting);
    ptt = false;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    ptt = true;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    configASSERT(receiver.status.transmitting && bk_registers[0x36] == 0xe4ff);
    ptt = false;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    settings.power = FM_POWER_LOW;
    ptt = true;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, false);
    configASSERT(receiver.status.tx_blocked && !receiver.status.transmitting);
    ptt = false;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    bk_registers[0x0c] = 2;
    settings.tx_admit = 1;
    ptt = true;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    configASSERT(receiver.status.tx_blocked && !receiver.status.transmitting);
    ptt = false;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    settings.tx_admit = 2;
    ptt = true;
    fm_rx_update(&receiver, &calibration, &settings, true, false, ptt, true);
    configASSERT(receiver.status.transmitting);
    ptt = false;
    fm_rx_update(&receiver, &calibration, &settings, false, false, ptt, false);
}

static bool mock_contact(uint32_t address, uint8_t *out, size_t size)
{
    static const uint8_t record[21] = {1, 0x91};
    if (address != 0x5e000u + 2u * sizeof record || size != sizeof record) {
        return false;
    }
    memcpy(out, record, size);
    return true;
}

static void verify_dmr(void)
{
    /* UART vectors captured by executing the stock channel-select and PTT routines. */
    static const uint8_t config[][31] = {
        {0x68,0x3e,1,1,0,0,0,15,15,15,15,15,15,15,15,15,15,15,15,15,15,15,15,0x10},
        {0x68,0x82,1,1,0x93,0xa3,0,20,2,7,1,0x19,0xef,0x7b,8,0x19,0xef,0x7b,8,2,0,0,0,0x91,0,1,0,0,0x10},
        {0x68,0x62,1,1,0x85,0x99,0,2,1,1,0x10},
        {0x68,2,1,1,0x85,0xeb,0,1,0x11,0x10},
        {0x68,0x0b,1,1,0x85,0xe2,0,1,0x11,0x10},
        {0x68,0x4d,1,1,0x92,0xa0,0,1,4,0x10},
        {0x68,0x55,1,1,0x95,0x98,0,1,1,0x10},
        {0x68,0x5d,1,1,0,0,0,22,0,0x0a,0xff,0xc8,1,0x28,0xff,0x14,2,0x50,
         0xff,0x14,3,0x50,0xff,0x14,4,0x50,0xff,0x14,5,0x50,0x10},
        {0x68,0x0c,1,1,0x96,0xe1,0,1,0,0x10},
        {0x68,0x49,1,1,0x86,0xb1,0,4,0,0,0,0,0x10},
        {0x68,0x2a,1,1,0xfc,0x89,0,4,0x67,0x45,0x23,0x01,0x10},
        {0x68,0x84,1,1,0,0,0,1,0,0x10},
        {0x68,0x81,1,1,0x86,0x7b,0,2,0,0,0x10},
    };
    static const uint8_t key[] = {0x68,6,1,1,0x03,0xe3,0,5,2,0,0,0,0x91,0x10};
    static const uint8_t unkey[] = {0x68,6,1,0xff,0x02,0xe5,0,5,2,0,0,0,0x91,0x10};
    static const uint8_t leave[] = {0x68,0x42,1,1,0,0,0,1,0xff,0x10};
    static const uint8_t call[] = {2,0,0,0,0x91,0,0,0x12,0x34};
    static const uint8_t settings[DMR_SETTINGS_SIZE] = {
        [0x180] = 0x67, 0x45, 0x23, 0x01, [0x187] = 17, [0x188] = 17, [0x193] = 4
    };
    const StockChannel channel = {.mode = STOCK_DMR, .rx_10hz = 43512500, .tx_10hz = 43512500,
        .time_slot = 2, .color_code = 7, .options = 7, .contact = 2, .power = 1};
    DmrProfile profile;
    StockChannel override = channel;
    override.options |= 8u;
    override.channel_id = 0x16776415u;
    configASSERT(dmr_load(&profile, &override, settings, 0, mock_contact) == DMR_PROFILE_READY);
    configASSERT(profile.radio_id == override.channel_id);
    override.channel_id = 0x16776416u;
    configASSERT(dmr_load(&profile, &override, settings, 0, mock_contact) == DMR_PROFILE_UNSUPPORTED);
    override.channel_id = 0x012a4567u;
    configASSERT(dmr_load(&profile, &override, settings, 0, mock_contact) == DMR_PROFILE_UNSUPPORTED);
    override = channel;
    override.tx_10hz = 14550000;
    configASSERT(dmr_load(&profile, &override, settings, 0, mock_contact) == DMR_PROFILE_READY);
    configASSERT(!profile.tx_permitted);
    override.rx_group = 1;
    configASSERT(dmr_load(&profile, &override, settings, 0, mock_contact) == DMR_PROFILE_READ_ERROR);
    configASSERT(dmr_load(&profile, &channel, settings, 0, mock_contact) == DMR_PROFILE_READY);
    char id[DMR_ID_TEXT_SIZE];
    dmr_id_text(id, profile.radio_id);
    configASSERT(strcmp(id, "01234567") == 0);
    dmr_id_text(id, 0xaaaaaaaau);
    configASSERT(strcmp(id, "16777215") == 0);
    Hf6853 modem = {.io = {mock_power, mock_write}, .phase = HF6853_LISTEN, .stats.startup_sent = true};
    DmrRadio dmr = {0};
    uint32_t now = xTaskGetTickCount();
    /* Captured VFO handoff: the sleeping modem wakes 3 ms after STOP_RX.
     * A LEAVE_DMR sent at +1 ms is lost and must not grant bus ownership. */
    stop_count = leave_count = 0;
    modem_raw_event(&modem, HF_CMD_STOP_RX, HF_DIR_SLEEP, 0, NULL, 0);
    configASSERT(!dmr_prepare_fm(&dmr, &modem, now));
    configASSERT(stop_count == 1 && leave_count == 0 && dmr.status.phase == DMR_LEAVING);
    for (unsigned ms = 1; ms <= 20; ++ms) {
        if (ms == 3) modem_raw_event(&modem, HF_CMD_STOP_RX, HF_DIR_WAKE, 0, NULL, 0);
        dmr_tick(&dmr, &modem, &profile, ++now, DMR_OFF, false, true);
        configASSERT(leave_count == (ms == 20));
        configASSERT(!dmr_prepare_fm(&dmr, &modem, now));
    }
    configASSERT(sent_size == sizeof leave && memcmp(sent_frame, leave, sent_size) == 0);
    modem_raw_event(&modem, HF_CMD_LEAVE_DMR, HF_DIRECTION_MODULE, 0, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_OFF, false, true);
    now += 20;
    dmr_tick(&dmr, &modem, &profile, now, DMR_OFF, false, true);
    configASSERT(dmr_prepare_fm(&dmr, &modem, ++now));
    configASSERT(stop_count == 1 && leave_count == 1);
    dmr_tick(&dmr, &modem, &profile, now, DMR_SELECTED, false, true);
    configASSERT(!dmr.fm_released);
    for (unsigned i = 0; i < sizeof config / sizeof config[0]; ++i) {
        configASSERT(sent_size == config[i][7] + 9u && memcmp(sent_frame, config[i], sent_size) == 0);
        if (i != 7 && i != 11) {
            modem_event(&modem, config[i][1], 0, NULL, 0);
        }
        now += 20;
        dmr_tick(&dmr, &modem, &profile, now, DMR_SELECTED, false, true);
    }
    configASSERT(dmr.status.phase == DMR_LISTENING);
    profile.channel.tx_admit = 1;
    modem_event(&modem, 0x59, 0, (uint8_t[]){1}, 1);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(dmr.status.ptt_blocked && dmr.status.phase == DMR_LISTENING);
    modem_event(&modem, 0x59, 0, (uint8_t[]){0}, 1);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(dmr.status.ptt_blocked && dmr.status.phase == DMR_LISTENING);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, false, true);
    configASSERT(!dmr.status.ptt_blocked);
    profile.channel.tx_admit = 0;
    modem_event(&modem, 6, 0x60, call, sizeof call);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, false, true);
    configASSERT(dmr_audio && dmr.status.call.source == 0x1234 && dmr.status.call.destination == 0x91);
    static const uint8_t quality_query[] = {0x68,0x05,0x01,0x01,0x94,0xe8,0,1,2,0x10};
    configASSERT(sent_size == sizeof quality_query && memcmp(sent_frame, quality_query, sent_size) == 0);
    modem_event(&modem, 0x05, 0, (uint8_t[]){41}, 1);
    modem_event(&modem, 0x62, 0, (uint8_t[10]){[9] = 2}, 10);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, false, true);
    configASSERT(dmr.status.quality_valid && dmr.status.quality == 41 && dmr.status.rx_slot == 2);
    dmr_id_text(id, dmr.status.call.source);
    configASSERT(strcmp(id, "00001234") == 0);
    modem_event(&modem, 6, 0x62, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, false, true);
    configASSERT(dmr_audio && dmr.status.call.state == 0x60);
    modem_event(&modem, 6, 0x64, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, false, true);
    configASSERT(dmr_audio && dmr.status.call.state == 0x60);
    modem_event(&modem, 0x04, 0, (uint8_t[]){3}, 1);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(!dmr_audio && dmr.status.phase == DMR_KEYING);
    configASSERT(!dmr.status.quality_valid && !dmr.status.rx_slot);
    configASSERT(sent_size == sizeof key && memcmp(sent_frame, key, sent_size) == 0);
    /* Split-frequency repeater/hotspot reports 0x75 while CSBK Downlink Activate runs. */
    modem_event(&modem, 6, HF_CALL_REPEATER_WAKING, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, now + 4, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_KEYING);
    dmr_tick(&dmr, &modem, &profile, now + 1500, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_KEYING);
    now += 1500;
    modem_event(&modem, 6, 0x61, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_TX);
    modem_event(&modem, 6, 0x70, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_TX);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, false, true);
    configASSERT(dmr.status.phase == DMR_UNKEYING);
    configASSERT(sent_size == sizeof unkey && memcmp(sent_frame, unkey, sent_size) == 0);
    modem_event(&modem, 6, 0x6e, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_OFF, false, true);
    configASSERT(dmr.status.phase == DMR_LEAVING);
    now += 20;
    dmr_tick(&dmr, &modem, &profile, now, DMR_OFF, false, true);
    configASSERT(sent_size == sizeof leave && memcmp(sent_frame, leave, sent_size) == 0);
    modem_event(&modem, 0x42, 0, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_OFF, false, true);
    configASSERT(dmr.status.phase == DMR_LEAVING);
    now += 20;
    dmr_tick(&dmr, &modem, &profile, now, DMR_OFF, false, true);
    configASSERT(dmr.status.phase == DMR_IDLE);
    configASSERT(dmr_prepare_fm(&dmr, &modem, now) && leave_count == 2);
    /* Missing both replies must recover with the modem powered off, never
     * by assuming a live digital modem has released the shared RF bus. */
    dmr.status.phase = DMR_LISTENING;
    dmr.fm_released = false;
    modem_power = true;
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_OFF, false, true);
    for (unsigned i = 0; i < 3; ++i) {
        now += 20;
        dmr_tick(&dmr, &modem, &profile, now, DMR_OFF, false, true);
        configASSERT(!dmr.fm_released);
    }
    configASSERT(leave_count == 4 && !modem_power && modem.phase == HF6853_POWER_OFF);
    modem.phase = HF6853_LISTEN;
    dmr.status.phase = DMR_UNKEYING;
    dmr.started = now;
    modem_power = true;
    dmr_tick(&dmr, &modem, &profile, now + 999, DMR_SELECTED, false, true);
    configASSERT(dmr.status.phase == DMR_UNKEYING && modem.phase == HF6853_LISTEN && modem_power);
    dmr_tick(&dmr, &modem, &profile, now + 1000, DMR_SELECTED, false, true);
    configASSERT(dmr.status.phase == DMR_ERROR && modem.phase == HF6853_POWER_OFF && !modem_power);

    dmr = (DmrRadio){0};
    now += 1100;
    dmr_tick(&dmr, &modem, &profile, now, DMR_SELECTED, false, true);
    dmr_tick(&dmr, &modem, &profile, now + 8999, DMR_SELECTED, false, true);
    configASSERT(dmr.status.phase == DMR_STARTING);
    dmr_tick(&dmr, &modem, &profile, now + 9000, DMR_SELECTED, false, true);
    configASSERT(dmr.status.phase == DMR_ERROR);
}

static void verify_dmr_bursts(void)
{
    Hf6853 modem = {.io = {mock_power, mock_write}, .phase = HF6853_LISTEN, .stats.startup_sent = true};
    DmrRadio dmr = {.status.phase = DMR_UNKEYING};
    DmrProfile profile = {0};
    const uint8_t call[] = {2, 0, 0, 0, 0x91, 0, 0, 0x12, 0x34};
    /* The radio task drains several frames before ticking the state machine. */
    modem_event(&modem, 6, 0x6e, NULL, 0);
    modem_event(&modem, 6, 0x60, call, sizeof call);
    dmr_tick(&dmr, &modem, &profile, 10, DMR_SELECTED, false, true);
    configASSERT(dmr.status.phase == DMR_LISTENING && dmr_audio && dmr.status.call.source == 0x1234);
    modem_event(&modem, 6, 0x6f, NULL, 0);
    modem_event(&modem, 6, 0x62, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, 11, DMR_SELECTED, false, true);
    configASSERT(!dmr_audio && dmr.status.call.state != HF_CALL_RX_START);
    modem_event(&modem, 6, 0x60, call, sizeof call);
    modem_event(&modem, 6, 0x62, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, 12, DMR_SELECTED, false, true);
    configASSERT(dmr_audio && dmr.status.call.state == HF_CALL_RX_START);

    modem_event(&modem, 6, 0x6c, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, 13, DMR_SELECTED, true, true);
    dmr_tick(&dmr, &modem, &profile, 14, DMR_SELECTED, true, true);
    configASSERT(!dmr_audio && dmr.status.phase == DMR_CONFIGURING && sent_frame[1] == 0x3e);
    dmr_tick(&dmr, &modem, &profile, 35, DMR_SELECTED, false, true);
    configASSERT(sent_frame[1] == 0x82);
    modem_event(&modem, 0x82, 0, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, 36, DMR_SELECTED, false, true);
    configASSERT(sent_frame[1] == 0x62);
    modem_event(&modem, 0x62, 0, (uint8_t[10]){[9] = 2}, 10);
    configASSERT(modem.pending && modem.rx_slot == 2);
    modem_event(&modem, 0x62, 0, NULL, 0);
    configASSERT(!modem.pending);

    dmr.status.phase = DMR_KEYING;
    modem_event(&modem, 6, 0x61, NULL, 0);
    modem_event(&modem, 6, 0x6f, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, 37, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_TX);
    modem_event(&modem, 6, 0x6c, NULL, 0);
    modem_event(&modem, 6, 0x62, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, 38, DMR_SELECTED, true, true);
    configASSERT(modem.phase == HF6853_POWER_OFF && !dmr_audio);
    dmr_tick(&dmr, &modem, &profile, 39, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_STARTING && sent_frame[1] == 0x62);

    /* Repeater wake-up failure (0x6C) during keying reloads the channel without
     * power-cycling HF6853 and holds repeater_failed until PTT is released. */
    modem = (Hf6853){.io = {mock_power, mock_write}, .phase = HF6853_LISTEN, .stats.startup_sent = true};
    dmr = (DmrRadio){.status.phase = DMR_KEYING};
    ptt = true;
    modem_event(&modem, 6, HF_CALL_REPEATER_WAKING, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, 50, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_KEYING && !dmr.status.repeater_failed);
    modem_event(&modem, 6, HF_CALL_REPEATER_FAILED, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, 51, DMR_SELECTED, true, true);
    configASSERT(modem.phase == HF6853_LISTEN && dmr.status.phase == DMR_RETUNING &&
                 dmr.status.repeater_failed && dmr.ptt_latched);
    dmr_tick(&dmr, &modem, &profile, 52, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_CONFIGURING && dmr.status.repeater_failed && sent_frame[1] == 0x3e);
    uint32_t reload_now = 52;
    for (unsigned step = 0; step < 13; ++step) {
        if (modem.pending && sent_frame[1] != 0x3e) {
            modem_event(&modem, sent_frame[1], 0, NULL, 0);
        }
        reload_now += 20;
        dmr_tick(&dmr, &modem, &profile, reload_now, DMR_SELECTED, true, true);
    }
    configASSERT(dmr.status.phase == DMR_LISTENING && dmr.status.repeater_failed && dmr.ptt_latched);
    dmr_tick(&dmr, &modem, &profile, reload_now + 10, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_LISTENING && dmr.status.repeater_failed);
    ptt = false;
    dmr_tick(&dmr, &modem, &profile, reload_now + 20, DMR_SELECTED, false, true);
    configASSERT(dmr.status.phase == DMR_LISTENING && !dmr.status.repeater_failed && !dmr.ptt_latched);
}

static void verify_dmr_runtime_bias(void)
{
    DmrProfile profile = {.channel = {.rx_10hz = 43850000, .tx_10hz = 43050000},
                          .tx_permitted = true, .ultra_low = true};
    Hf6853 modem = {.io = {mock_power, mock_write}, .phase = HF6853_LISTEN};
    DmrRadio dmr = {.status.phase = DMR_CONFIGURING, .step = 12};
    const uint8_t bias_command = HF6853_RUNTIME_PA_BIAS;
    uint32_t now = 20;
    ptt = true;
    dmr_tick(&dmr, &modem, &profile, now, DMR_SELECTED, true, true);
    configASSERT(modem.pending && sent_frame[1] == bias_command);
    configASSERT(memcmp(sent_frame + 8, (const uint8_t[]){1, 1, 1, 1, 1}, 5) == 0);
    modem_event(&modem, bias_command, 0, (const uint8_t[]){1}, 1);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_CONFIGURING && modem.pending && sent_frame[1] == bias_command);
    modem_event(&modem, bias_command, 0, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_LISTENING && dmr.ptt_latched);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(sent_frame[1] == bias_command);

    ptt = false;
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, false, true);
    ptt = true;
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_TX_BIAS && sent_frame[1] == bias_command);
    ptt = false;
    modem_event(&modem, bias_command, 0, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, false, true);
    configASSERT(dmr.status.phase == DMR_LISTENING && sent_frame[1] == bias_command);

    ptt = true;
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_TX_BIAS && sent_frame[1] == bias_command);
    modem_event(&modem, bias_command, 0, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_KEYING && sent_frame[1] == 0x06 && selected_uhf);

    dmr = (DmrRadio){.status.phase = DMR_LISTENING};
    profile.channel.rx_10hz = profile.channel.tx_10hz = 14550000;
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(sent_frame[1] == bias_command && sent_frame[9] == 2 && sent_frame[12] == 1);
    modem_event(&modem, bias_command, 1, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_ERROR && sent_frame[1] == bias_command && modem.phase == HF6853_POWER_OFF);

    modem.phase = HF6853_LISTEN;
    dmr = (DmrRadio){.status.phase = DMR_LISTENING};
    dmr_tick(&dmr, &modem, &profile, ++now, DMR_SELECTED, true, true);
    dmr_tick(&dmr, &modem, &profile, now + 100, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_ERROR && sent_frame[1] == bias_command && modem.phase == HF6853_POWER_OFF);

    /* Waking from HF6853 15 s idle sleep emits 3E/3F and can drop the first B8 or 06 frame. */
    modem.phase = HF6853_LISTEN;
    dmr = (DmrRadio){.status.phase = DMR_LISTENING};
    modem_raw_event(&modem, HF_CMD_STOP_RX, HF_DIR_SLEEP, 0, NULL, 0);
    configASSERT(modem.asleep);
    now += 200;
    dmr_tick(&dmr, &modem, &profile, now, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_TX_BIAS && sent_frame[1] == bias_command);
    sent_frame[1] = 0;
    modem_raw_event(&modem, HF_CMD_STOP_RX, HF_DIR_WAKE, 0, NULL, 0);
    configASSERT(!modem.asleep && modem.events.woke);
    dmr_tick(&dmr, &modem, &profile, now + 2, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_TX_BIAS && sent_frame[1] == 0);
    dmr_tick(&dmr, &modem, &profile, now + 30, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_TX_BIAS && sent_frame[1] == bias_command && dmr.wake_retried);
    modem_event(&modem, bias_command, 0, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, now + 45, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_KEYING && sent_frame[1] == 0x06);

    /* Same single wake-retry safeguard for normal-power DMR_KEYING if 06 is swallowed on wake. */
    sent_frame[1] = 0;
    modem_raw_event(&modem, HF_CMD_STOP_RX, HF_DIR_WAKE, 0, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, now + 47, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_KEYING && sent_frame[1] == 0);
    dmr_tick(&dmr, &modem, &profile, now + 195, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_KEYING && sent_frame[1] == 0x06 && dmr.wake_retried);
    modem_event(&modem, 6, 0x61, NULL, 0);
    dmr_tick(&dmr, &modem, &profile, now + 265, DMR_SELECTED, true, true);
    configASSERT(dmr.status.phase == DMR_TX);
    ptt = false;
}

static void verify_ysf_repeater(void)
{
    DmrProfile profile = {
        .channel = {.mode = STOCK_YSF, .rx_10hz = 43950000, .tx_10hz = 43450000,
                    .power = 1, .tx_limit_ms = 300000, .ysf = {.call = "BG1ABC", .rx_dg = 7, .tx_dg = 12}},
        .tx_permitted = true
    };
    const uint8_t token[] = {0,1};
    for (unsigned pass=0; pass<4; ++pass) {
        Hf6853 hf = {.io = {mock_power, mock_write}, .phase = HF6853_LISTEN, .stats.startup_sent = true};
        DmrRadio radio = {0};
        uint8_t version[] = {2,0,1,5,'Y','S','F',pass ? '4' : '3'};
        modem_raw_event(&hf, HF_CMD_VERSION, 0, 0, version, sizeof version);
        uint32_t now = UINT32_MAX - 5000;
        if (pass>=2) profile.channel.tx_limit_ms = 0;
        ptt = false;
        dmr_tick(&radio, &hf, &profile, now, DMR_SELECTED, ptt, true);
        const uint8_t *payload = sent_frame+8;
        configASSERT(sent_frame[1] == HF_CMD_YSF_CONFIG && payload[HF_YSF_TX_ALLOWED] == !!pass);
        if (pass) {
            configASSERT(sent_frame[7] == HF_YSF_CHANNEL_CONFIG && payload[HF_YSF_POWER] == 1);
            configASSERT(payload[HF_YSF_RX_DG] == 7 && payload[HF_YSF_TX_DG] == 12);
            configASSERT(!memcmp(payload+HF_YSF_TX_FREQUENCY, &profile.channel.tx_10hz, 4));
            configASSERT((payload[HF_YSF_TIMEOUT_LO] + 256u*payload[HF_YSF_TIMEOUT_HI]) ==
                         profile.channel.tx_limit_ms/1000u);
        }
        modem_raw_event(&hf, HF_CMD_YSF_CONFIG, 0, 0, token, 2);
        dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, false, true);
        ptt = true;
        dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, true, true);
        if (!pass) {
            configASSERT(radio.status.ptt_blocked && sent_frame[1] == HF_CMD_YSF_CONFIG);
            continue;
        }
        configASSERT(sent_frame[1] == HF_CMD_YSF_KEY && selected_uhf);
        modem_raw_event(&hf, HF_CMD_YSF_KEY, 0, 0, token, 2);
        dmr_tick(&radio, &hf, &profile, now+200, DMR_SELECTED, true, true);
        for (unsigned sec=1;sec<=299;sec++) {
            now += 1000;
            dmr_tick(&radio, &hf, &profile, now, DMR_SELECTED, true, true);
            configASSERT(radio.status.phase == DMR_TX && hf.pending && sent_frame[1] == HF_CMD_YSF_KEEPALIVE);
            if (sec==299 && pass!=1) break;
            modem_raw_event(&hf, HF_CMD_YSF_KEEPALIVE, 0, 0, token, 2);
        }
        if (pass==3) {
            modem_raw_event(&hf, HF_CMD_YSF_KEEPALIVE, 0, 0, (uint8_t[]){0,2}, 2);
            dmr_tick(&radio, &hf, &profile, now+401, DMR_SELECTED, true, true);
            configASSERT(radio.status.phase == DMR_ERROR && hf.phase == HF6853_POWER_OFF);
            continue;
        }
        ptt = pass==1;
        now += ptt ? 1000 : 1;
        dmr_tick(&radio, &hf, &profile, now, DMR_SELECTED, ptt, true);
        configASSERT(sent_frame[1] == HF_CMD_YSF_RELEASE);
        modem_raw_event(&hf, HF_CMD_YSF_KEEPALIVE, 0, 0, token, 2);
        configASSERT(hf.pending);
        modem_raw_event(&hf, HF_CMD_YSF_RELEASE, 0, 0, token, 2);
        dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, ptt, true);
        configASSERT(radio.status.phase == DMR_LISTENING && radio.ptt_latched == ptt);
    }
    ptt = false;
}

static void verify_ysf_runtime_bias(void)
{
    DmrProfile profile = {
        .channel = {.mode = STOCK_YSF, .rx_10hz = 14450000, .tx_10hz = 14450000,
                    .ysf = {.call = "BG1ABC"}},
        .tx_permitted = true, .ultra_low = true
    };
    Hf6853 hf = {.io = {mock_power, mock_write}, .phase = HF6853_LISTEN,
                 .stats.startup_sent = true, .ysf_capable = true, .ysf_tx_capable = true};
    DmrRadio radio = {0};
    const uint8_t token[] = {0, 1};
    const uint8_t bias = HF6853_RUNTIME_PA_BIAS;
    uint32_t now = 20;
    ptt = true;
    dmr_tick(&radio, &hf, &profile, now, DMR_SELECTED, ptt, true);
    configASSERT(sent_frame[1] == HF_CMD_YSF_CONFIG && sent_frame[7] == HF_YSF_CONFIG_SIZE &&
                 sent_frame[8+HF_YSF_TX_ALLOWED] == 1 &&
                 sent_frame[8+HF_YSF_POWER] == 0);
    modem_raw_event(&hf, HF_CMD_YSF_CONFIG, 0, 0, token, sizeof token);
    dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, ptt, true);
    configASSERT(hf.pending && sent_frame[1] == bias &&
                 !memcmp(sent_frame + 8, (const uint8_t[]){1, 2, 1, 1, 1}, 5));
    modem_event(&hf, bias, 0, NULL, 0);
    dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, ptt, true);
    configASSERT(radio.status.phase == DMR_LISTENING && radio.ptt_latched && sent_frame[1] == bias);

    /* A rejected bias, interrupted press and valid fresh press, in order. */
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        ptt = false;
        dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, ptt, true);
        ptt = true;
        dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, ptt, true);
        configASSERT(radio.status.phase == DMR_TX_BIAS && sent_frame[1] == bias && sent_frame[12] == 1 && hf.pending);
        modem_event(&hf, bias, 0, token, 2);
        configASSERT(hf.pending);
        if (attempt == 1) {
            ptt = false;
            dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, ptt, true);
            ptt = true;
        }
        modem_event(&hf, bias, attempt == 0, NULL, 0);
        dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, ptt, true);
        if (attempt < 2) {
            configASSERT(radio.status.phase == DMR_LISTENING && sent_frame[1] == bias);
            if (!attempt) configASSERT(radio.status.ptt_blocked);
        }
    }
    configASSERT(radio.status.phase == DMR_KEYING && sent_frame[1] == HF_CMD_YSF_KEY && !selected_uhf);
    modem_raw_event(&hf, HF_CMD_YSF_KEY, 0, 0, token, 2);
    dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, ptt, true);
    configASSERT(radio.status.phase == DMR_TX);
    ptt = false;
    dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, ptt, true);
    configASSERT(sent_frame[1] == HF_CMD_YSF_RELEASE);
    modem_raw_event(&hf, HF_CMD_YSF_RELEASE, 0, 0, token, 2);
    dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, ptt, true);
    ptt = true;
    dmr_tick(&radio, &hf, &profile, ++now, DMR_SELECTED, ptt, true);
    dmr_tick(&radio, &hf, &profile, now + 100, DMR_SELECTED, ptt, true);
    configASSERT(sent_frame[1] == bias && radio.status.phase == DMR_ERROR && hf.phase == HF6853_POWER_OFF);
    ptt = false;
}

static void verify(void *argument)
{
    (void)argument;
    vTaskDelay(10);
    uint8_t frame[10];
    uint8_t payload = 1;
    size_t size = hf6853_make_frame(frame, sizeof frame, 0x25, 1, 1, &payload, 1);
    if (worker_iterations < 2 || size != sizeof frame || frame[4] != 0x95 || frame[5] != 0xc8) {
        radio_panic();
    }
    verify_fm_rx();
    verify_fm_tx();
    verify_dmr();
    verify_dmr_bursts();
    verify_dmr_runtime_bias();
    verify_ysf_runtime_bias();
    verify_ysf_repeater();
    finish(0);
    for (;;) {
    }
}

int main(void)
{
    xTaskCreateStatic(worker, "worker", 128, NULL, 1, worker_stack, &worker_buffer);
    xTaskCreateStatic(verify, "verify", sizeof check_stack / sizeof check_stack[0], NULL, 2, check_stack, &check_buffer);
    __asm volatile("cpsie i");
    vTaskStartScheduler();
    radio_panic();
}

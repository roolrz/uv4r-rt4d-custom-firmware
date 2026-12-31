#ifndef RADIO_APP_TASKS_H
#define RADIO_APP_TASKS_H

#include "FreeRTOS.h"
#include "board.h"
#include "dmr.h"
#include "fm_rx.h"
#include "packet.h"
#include "hf6853.h"

enum { UI_PRIORITY = 1, INPUT_PRIORITY, DEVICE_PRIORITY, RADIO_PRIORITY };

typedef struct {
    const FmCalibration *calibration;
    const uint8_t *stock_settings;
    bool settings_valid;
} RadioConfig;

typedef struct {
    PacketConfig packet;
    FmSettings fm;
    DmrProfile dmr;
    uint32_t dmr_revision;
    bool fm_enabled;
    bool aprs_enabled;
    bool monitor;
    bool dmr_enabled;
    bool hf_live;
    bool ptt_enabled;
    bool led_enabled;
} RadioRequest;

typedef struct {
    FmStatus fm;
    DmrStatus dmr;
    uint32_t dmr_revision;
    Hf6853Stats hf_stats;
    Hf6853Phase hf_phase;
    uint32_t hf_dropped;
} RadioStatus;

typedef struct {
    uint32_t mv;
    bool valid;
    bool tx_allowed;
} BatteryStatus;

typedef enum { SWD_BOOT, SWD_ATTACHED, SWD_OFF, SWD_MANUAL } SwdMode;

typedef struct {
    TickType_t at;
    uint32_t keys;
    uint32_t ambiguous;
    bool resync;
} InputEvent;

void task_ui_start(RadioConfig *radio_config);
void task_radio_start(RadioConfig config);
void task_device_start(void);
void task_input_start(void);

typedef enum { HF_CONTROL_NONE, HF_VERSION, HF_QUALITY, HF_RESTART } HfControl;
bool radio_hf_control(HfControl action);
bool radio_console_version(uint8_t version[4]);
bool radio_bridge_acquire(void);
void radio_bridge_release(void);
/* Return the number of programming UART bytes received inside the copy. */
uint32_t radio_set_request(const RadioRequest *request);
RadioStatus radio_read_status(void);
void radio_read_packet(PacketReport *report);
void radio_read_packet_stats(PacketStats *stats);

BatteryStatus device_read_battery(void);
void device_set_backlight(uint8_t level);
bool device_test_led(BoardRadioLed led);
void device_set_led(BoardRadioLed led);
void device_set_swd(bool enabled);
SwdMode device_swd_mode(void);

void input_wait(TickType_t timeout);
bool input_read_event(InputEvent *event);

#endif

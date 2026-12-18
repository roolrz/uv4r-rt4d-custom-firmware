#include "app_tasks.h"
#include "task.h"

static StaticTask_t task_data;
static StackType_t stack[192];
static TaskHandle_t handle;
static TickType_t swd_boot_ticks;
static BatteryStatus battery;
static BoardRadioLed led_request;
static uint8_t light_request;
static SwdMode swd_mode;
static SwdMode swd_request;

BatteryStatus device_read_battery(void)
{
    taskENTER_CRITICAL();
    BatteryStatus snapshot = battery;
    taskEXIT_CRITICAL();
    return snapshot;
}

static BoardRadioLed test_led;
static TickType_t test_start;

bool device_test_led(BoardRadioLed led)
{
    taskENTER_CRITICAL();
    bool available = swd_mode == SWD_OFF && led_request == BOARD_LED_OFF;
    if (available) {
        test_led = led;
        test_start = xTaskGetTickCount();
    }
    taskEXIT_CRITICAL();
    if (available) xTaskNotifyGive(handle);
    return available;
}

void device_set_led(BoardRadioLed led)
{
    taskENTER_CRITICAL();
    bool changed = led != led_request;
    led_request = led;
    taskEXIT_CRITICAL();
    if (changed) {
        xTaskNotifyGive(handle);
    }
}

void device_set_backlight(uint8_t level)
{
    taskENTER_CRITICAL();
    light_request = level;
    taskEXIT_CRITICAL();
    xTaskNotifyGive(handle);
}

void device_set_swd(bool enabled)
{
    taskENTER_CRITICAL();
    swd_request = enabled ? SWD_MANUAL : SWD_OFF;
    taskEXIT_CRITICAL();
    xTaskNotifyGive(handle);
}

SwdMode device_swd_mode(void)
{
    taskENTER_CRITICAL();
    SwdMode mode = swd_mode;
    taskEXIT_CRITICAL();
    return mode;
}

static void task_device(void *argument)
{
    (void)argument;
    const TickType_t battery_period = pdMS_TO_TICKS(500);
    TickType_t last_sample = xTaskGetTickCount() - battery_period;
    bool tx_locked = false;
    SwdMode mode = SWD_BOOT;
    BoardRadioLed shown_led = BOARD_LED_OFF;
    uint8_t shown_light = 0;

    for (;;) {
        TickType_t now = xTaskGetTickCount();
        if (now - last_sample >= battery_period) {
            BatteryStatus sample = {0};
            sample.valid = board_battery_mv(&sample.mv);
            if (sample.valid) {
                /* Stock 0x08010910 and 0x0801E18C compare truncated tenth-volts. */
                uint32_t tenths = sample.mv / 100u;
                if (tenths <= 60u) {
                    tx_locked = true;
                } else if (tenths >= 64u) {
                    tx_locked = false;
                }
            }
            sample.tx_allowed = sample.valid && !tx_locked;
            taskENTER_CRITICAL();
            battery = sample;
            taskEXIT_CRITICAL();
            last_sample = now;
        }

        taskENTER_CRITICAL();
        SwdMode next = swd_request;
        swd_request = SWD_BOOT;
        BoardRadioLed led = led_request;
        if (led != BOARD_LED_OFF || next == SWD_MANUAL ||
            xTaskGetTickCount() - test_start >= pdMS_TO_TICKS(2000)) {
            test_led = BOARD_LED_OFF;
        }
        if (led == BOARD_LED_OFF) led = test_led;
        uint8_t light = light_request;
        taskEXIT_CRITICAL();
        if (next == SWD_BOOT) {
            next = mode;
            if (mode == SWD_BOOT && now >= swd_boot_ticks) {
                next = board_swd_attached() ? SWD_ATTACHED : SWD_OFF;
            } else if (mode == SWD_ATTACHED && !board_swd_attached()) {
                next = SWD_OFF;
            }
        }
        bool pins_changed = next != mode;
        if (pins_changed) {
            /* Serialize GPIOA pin mode updates with RF and the shared PTT/UART pin. */
            taskENTER_CRITICAL();
            board_swd_enable(next != SWD_OFF);
            mode = next;
            swd_mode = next;
            taskEXIT_CRITICAL();
        }
        if (pins_changed || led != shown_led) {
            board_radio_led(led);
            shown_led = led;
        }
        if (light != shown_light) {
            board_backlight(light);
            shown_light = light;
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
    }
}

void task_device_start(void)
{
    uint32_t elapsed = board_boot_elapsed_ms();
    swd_boot_ticks = elapsed >= 10000u ? 0 : pdMS_TO_TICKS(10000u - elapsed);
    handle = xTaskCreateStatic(task_device, "task_device", sizeof stack / sizeof stack[0],
                              NULL, DEVICE_PRIORITY, stack, &task_data);
    configASSERT(handle != NULL);
}

#include "app_tasks.h"
#include "task.h"

static StaticTask_t task_data;
static StackType_t stack[384];
static RadioConfig config;
static RadioRequest request;
static RadioStatus status;
static Hf6853 modem;

void radio_set_request(const RadioRequest *next)
{
    taskENTER_CRITICAL();
    request = *next;
    taskEXIT_CRITICAL();
}

RadioStatus radio_read_status(void)
{
    taskENTER_CRITICAL();
    RadioStatus snapshot = status;
    taskEXIT_CRITICAL();
    return snapshot;
}

static void task_radio(void *argument)
{
    (void)argument;
    board_hf_prepare();
    const Hf6853Io io = {board_hf_power, board_hf_write};
    FmReceiver receiver = {0};
    DmrRadio dmr = {0};
    DmrProfile active_dmr = {0};
    uint32_t active_revision = 0;
    TickType_t last_ptt_release = xTaskGetTickCount();
    bool ptt_armed = false;
    bool dmr_tx_confirmed = false;
    uint32_t dropped = board_hf_dropped();
    hf6853_start(&modem, io, last_ptt_release);

    for (;;) {
        TickType_t now = xTaskGetTickCount();
        uint32_t losses = board_hf_dropped();
        if (losses != dropped) {
            board_hf_flush();
            hf6853_discard_rx(&modem);
            modem.events.uart_loss = true;
            dropped = losses;
        }
        uint8_t byte;
        /* Bound the work per wake even if the UART has a backlog. */
        for (unsigned i = 0; i < 256 && board_hf_read(&byte); ++i) {
            hf6853_receive(&modem, byte, now);
        }
        taskENTER_CRITICAL();
        FmSettings fm = request.fm;
        bool fm_enabled = request.fm_enabled;
        bool monitor = request.monitor;
        bool digital = request.dmr_enabled;
        bool keying = request.ptt_enabled;
        bool show_led = request.led_enabled;
        uint32_t revision = request.dmr_revision;
        if (digital && (dmr.status.phase == DMR_IDLE || dmr.status.phase == DMR_RETUNING)) {
            active_dmr = request.dmr;
            active_revision = revision;
        }
        taskEXIT_CRITICAL();

        DmrSelection selection = !digital ? DMR_OFF : revision == active_revision ? DMR_SELECTED : DMR_RESELECT;
        bool tx_power_ok = device_read_battery().tx_allowed && config.settings_valid;
        /* PA12 is the TX interlock. A release must bypass the panel event queue. */
        bool ptt = board_ptt_pressed();
        if (!keying) {
            ptt_armed = false;
        } else if (!ptt) {
            ptt_armed = true;
        }
        if (!ptt || !keying) {
            last_ptt_release = now;
        }
        ptt = ptt && ptt_armed && now - last_ptt_release >= pdMS_TO_TICKS(12);
        bool analog = fm_enabled && !digital && dmr.status.phase == DMR_IDLE &&
                      (modem.phase == HF6853_LISTEN || modem.phase == HF6853_POWER_OFF);
        uint32_t tx_frequency = fm.tx_10hz ? fm.tx_10hz : fm.frequency_10hz;
        bool fm_tx_allowed = tx_power_ok && !fm.receive_only &&
                             stock_tx_frequency_allowed(config.stock_settings, tx_frequency);
        fm_rx_update(&receiver, config.calibration, &fm, analog, monitor, ptt, fm_tx_allowed);
        if (!analog && !(selection == DMR_SELECTED && dmr.status.phase == DMR_ERROR)) {
            hf6853_tick(&modem, xTaskGetTickCount());
        }
        dmr_tick(&dmr, &modem, &active_dmr, xTaskGetTickCount(), selection,
                 ptt && board_ptt_pressed(), tx_power_ok);
        dmr.status.busy = dmr.status.phase == DMR_LISTENING && revision == active_revision &&
                          (dmr.status.call.state == HF_CALL_RX_START ||
                           (modem.channel_busy && now - modem.busy_since_ms < 500u));
        dmr_tx_confirmed = dmr.status.phase == DMR_TX ||
                           (dmr_tx_confirmed && dmr.status.phase == DMR_UNKEYING);
        bool transmitting = receiver.status.transmitting || dmr_tx_confirmed;
        bool carrier = receiver.status.rf_carrier || dmr.status.busy;
        device_set_led(!show_led ? BOARD_LED_OFF : transmitting ? BOARD_LED_TX :
                       carrier ? BOARD_LED_RX : BOARD_LED_OFF);
        taskENTER_CRITICAL();
        status = (RadioStatus){
            .fm = receiver.status,
            .dmr = dmr.status,
            .dmr_revision = active_revision,
            .hf_stats = modem.stats,
            .hf_phase = modem.phase,
            .hf_dropped = dropped
        };
        taskEXIT_CRITICAL();
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

void task_radio_start(RadioConfig initial_config)
{
    config = initial_config;
    configASSERT(xTaskCreateStatic(task_radio, "task_radio", sizeof stack / sizeof stack[0],
                                   NULL, RADIO_PRIORITY, stack, &task_data));
}

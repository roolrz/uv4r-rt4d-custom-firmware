#include "app_tasks.h"
#include "task.h"
#include "hf_trace.h"
#include "packet_radio.h"

static StaticTask_t task_data;
static StackType_t stack[480];
static PacketConfig packet;
static RadioConfig config;
static RadioRequest request;
static RadioStatus status;
static Hf6853 modem;
static HfControl control;

/* UI requests ownership, but only task_radio may relinquish the modem,
 * between ticks and after both RF paths have fully stopped. */
static volatile bool bridge_requested, bridge_owned;

bool radio_bridge_acquire(void)
{
    taskENTER_CRITICAL();
    bool idle = !request.ptt_enabled && !request.fm_enabled && !request.dmr_enabled &&
                !request.hf_live && !status.fm.active && !status.fm.transmitting &&
                status.dmr.phase == DMR_IDLE && control == HF_CONTROL_NONE &&
                !bridge_requested && !bridge_owned;
    if (idle) bridge_requested = true;
    taskEXIT_CRITICAL();
    if (!idle) return false;
    while (!bridge_owned) vTaskDelay(1);
    return true;
}

void radio_bridge_release(void)
{
    bridge_requested = false;
    while (bridge_owned) vTaskDelay(1);
}

static bool hf_write(const uint8_t *frame, size_t size)
{
    if (!board_hf_write(frame, size)) {
        return false;
    }
    hf_trace_record(true, frame, size);
    return true;
}

static void hf_received(const uint8_t *frame, size_t size)
{
    hf_trace_record(false, frame, size);
}

bool radio_hf_control(HfControl action)
{
    taskENTER_CRITICAL();
    bool ready = status.dmr.phase == DMR_LISTENING ||
                 (action == HF_RESTART && status.dmr.phase == DMR_ERROR);
    bool accept = ready && request.hf_live && request.dmr_revision == status.dmr_revision &&
                  control == HF_CONTROL_NONE;
    if (accept) {
        control = action;
    }
    taskEXIT_CRITICAL();
    return accept;
}

/* Called from the serial console with PTT disabled. Keep ownership of the
 * modem in task_radio and wait for a new checksum-validated 0x25 reply. */
bool radio_console_version(uint8_t version[4])
{
    /* Allow for a cold start. Once the command is queued, a missing
     * response should not hold the console for an entire boot cycle. */
    enum { STARTUP_WAIT_MS = 4500, VERSION_REPLY_MS = 600 };
    TickType_t start = xTaskGetTickCount();
    TickType_t wait = pdMS_TO_TICKS(STARTUP_WAIT_MS);
    bool queued = false;
    uint32_t before = 0;
    while (xTaskGetTickCount() - start < wait) {
        taskENTER_CRITICAL();
        bool safe = !request.ptt_enabled && !request.fm_enabled &&
                    !bridge_requested && !bridge_owned;
        bool fresh = queued && status.hf_stats.version_replies != before;
        if (fresh && safe) {
            for (unsigned i = 0; i < 4; ++i) version[i] = status.hf_stats.version[i];
        } else if (!queued && safe && control == HF_CONTROL_NONE &&
                   status.hf_phase == HF6853_LISTEN &&
                   (status.dmr.phase == DMR_IDLE || status.dmr.phase == DMR_LISTENING)) {
            before = status.hf_stats.version_replies;
            control = HF_VERSION;
            start = xTaskGetTickCount();
            wait = pdMS_TO_TICKS(VERSION_REPLY_MS);
            queued = true;
        }
        taskEXIT_CRITICAL();
        if (!safe || fresh) return safe && fresh;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return false;
}

uint32_t radio_set_request(const RadioRequest *next)
{
    taskENTER_CRITICAL();
    if (!next->hf_live || next->dmr_revision != request.dmr_revision) {
        control = HF_CONTROL_NONE;
    }
    /* Two or more arrivals here would overrun a single-byte UART if the
     * kernel critical section masked the programming port interrupt. */
    uint32_t before = board_service_rx_count();
    request = *next;
    uint32_t arrivals = board_service_rx_count() - before;
    taskEXIT_CRITICAL();
    return arrivals;
}

RadioStatus radio_read_status(void)
{
    taskENTER_CRITICAL();
    RadioStatus snapshot = status;
    taskEXIT_CRITICAL();
    return snapshot;
}

void radio_read_packet(PacketReport *report)
{
    taskENTER_CRITICAL();
    *report = *packet_last();
    taskEXIT_CRITICAL();
}

void radio_read_packet_stats(PacketStats *out)
{
    taskENTER_CRITICAL();
    *out = *packet_stats();
    taskEXIT_CRITICAL();
}

static void task_radio(void *argument)
{
    (void)argument;
    board_hf_prepare();
    const Hf6853Io io = {board_hf_power, hf_write};
    FmReceiver receiver = {0};
    DmrRadio dmr = {0};
    DmrProfile active_dmr = {0};
    uint32_t active_revision = 0;
    TickType_t last_ptt_release = xTaskGetTickCount();
    bool ptt_armed = false;
    bool dmr_tx_confirmed = false;
    bool own_activity = false;
    uint32_t own_activity_ms = 0;
    uint32_t dropped = board_hf_dropped();
    hf6853_start(&modem, io, last_ptt_release);
    modem.on_frame = hf_received;

    for (;;) {
        if (bridge_requested) {
            ptt_armed = false;
            board_dmr_speaker(false);
            board_hf_power(false);
            device_set_led(BOARD_LED_OFF);
            bridge_owned = true;
            while (bridge_requested) vTaskDelay(pdMS_TO_TICKS(5));
            hf6853_recover(&modem, xTaskGetTickCount());
            board_hf_flush();
            dropped = board_hf_dropped();
            dmr = (DmrRadio){0};
            dmr_tx_confirmed = own_activity = false;
            bridge_owned = false;
        }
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
        packet = request.packet;
        FmSettings fm = request.fm;
        bool fm_enabled = request.fm_enabled;
        bool monitor = request.monitor;
        bool digital = request.dmr_enabled;
        HfControl action = control;
        control = HF_CONTROL_NONE;
        bool keying = request.ptt_enabled;
        bool show_led = request.led_enabled;
        uint32_t revision = request.dmr_revision;
        if (digital && (dmr.status.phase == DMR_IDLE || dmr.status.phase == DMR_RETUNING)) {
            active_dmr = request.dmr;
            active_revision = revision;
        }
        taskEXIT_CRITICAL();

        DmrSelection selection = !digital ? DMR_OFF : revision == active_revision ? DMR_SELECTED : DMR_RESELECT;
        if (action == HF_RESTART) {
            board_dmr_speaker(false);
            hf6853_recover(&modem, now);
            dmr = (DmrRadio){0};
        } else if (action == HF_VERSION) {
            hf6853_query_version(&modem);
        } else if (action == HF_QUALITY) {
            hf6853_query_quality(&modem);
        }
        bool tx_power_ok = device_read_battery().tx_allowed && config.settings_valid;
        /* PA12 is the TX interlock. A release must bypass the panel event queue. */
        bool ptt_down = board_ptt_pressed();
        bool ptt = ptt_down;
        if (!keying) {
            ptt_armed = false;
        } else if (!ptt) {
            ptt_armed = true;
        }
        if (!ptt || !keying) {
            last_ptt_release = now;
        }
        ptt = ptt && ptt_armed && now - last_ptt_release >= pdMS_TO_TICKS(12);
        bool analog = fm_enabled && !digital && dmr_prepare_fm(&dmr, &modem, now);
        uint32_t tx_frequency = fm.tx_10hz ? fm.tx_10hz : fm.frequency_10hz;
        bool fm_tx_allowed = tx_power_ok && !fm.receive_only &&
                             stock_tx_frequency_allowed(config.stock_settings, tx_frequency);
        packet_radio_update(&receiver, config.calibration, &fm, analog, monitor, ptt,
                            fm_tx_allowed, &packet, now);
        if (!analog && !(selection == DMR_SELECTED && dmr.status.phase == DMR_ERROR)) {
            hf6853_tick(&modem, xTaskGetTickCount());
        }
        bool was_keyed = dmr.status.phase >= DMR_KEYING && dmr.status.phase <= DMR_UNKEYING;
        dmr_tick(&dmr, &modem, &active_dmr, xTaskGetTickCount(), selection,
                 ptt && board_ptt_pressed(), tx_power_ok);
        dmr.status.busy = dmr.status.phase == DMR_LISTENING && revision == active_revision &&
                          (dmr.status.call.state == HF_CALL_RX_START ||
                           (modem.channel_busy && now - modem.busy_since_ms < 500u));
        dmr_tx_confirmed = dmr.status.phase == DMR_TX ||
                           (dmr_tx_confirmed && dmr.status.phase == DMR_UNKEYING);
        /* Briefly indicate that the PTT frame was sent. Only a TX start
         * event may keep the lamp on through the rest of the call. */
        bool access_pulse = dmr.status.phase == DMR_KEYING &&
                            xTaskGetTickCount() - dmr.tx_started < pdMS_TO_TICKS(180);
        bool transmitting = receiver.status.transmitting || dmr_tx_confirmed || access_pulse;
        /* An HF6853 activity report can outlive our PTT release. Do not
         * display our own burst as RX. Keep the busy/admission logic intact. */
        if (!modem.channel_busy || now - own_activity_ms >= 500u ||
            modem.busy_since_ms != own_activity_ms) own_activity = false;
        if (was_keyed && modem.channel_busy) {
            own_activity = true;
            own_activity_ms = modem.busy_since_ms;
        }
        /* A repeater can continue reporting downlink activity while the
         * operator holds PTT, even after an early end-of-TX notification.
         * Only the TX state machine can request the TX lamp. */
        bool split_ptt = ptt_down && active_dmr.channel.rx_10hz != active_dmr.channel.tx_10hz;
        bool dmr_carrier = dmr.status.busy && !split_ptt &&
                           (!own_activity || dmr.status.call.state == HF_CALL_RX_START);
        bool carrier = (analog && receiver.status.rf_carrier) || dmr_carrier;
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

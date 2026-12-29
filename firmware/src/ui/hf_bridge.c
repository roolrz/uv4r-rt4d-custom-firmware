#include "hf_bridge.h"
#include "ui.h"
#include "task.h"

#include <string.h>

enum { POWER_OFF_MS = 250, PROBE_MS = 800, RETRY_MS = 4, HOLD_MS = 2000, IDLE_MS = 3000,
       CONFIRM_MS = 20000, FIRST_BYTE_MS = 30000 };

/* FM100B V1.0.16 Connectbf only. No erase, write or baud change follows. */
static bool probe_loader(void)
{
    static const uint8_t connect[] = {1, 0xe0, 0xfc, 1, 0};
    static const uint8_t ack[] = {4, 14, 5, 1, 0xe0, 0xfc, 1, 0};
    size_t used = 0;
    TickType_t start = xTaskGetTickCount();
    TickType_t sent = start - pdMS_TO_TICKS(RETRY_MS);
    board_hf_power(true);
    while (xTaskGetTickCount() - start < pdMS_TO_TICKS(PROBE_MS)) {
        uint8_t byte;
        for (unsigned n = 0; n < 128 && board_hf_read(&byte); ++n) {
            if (byte == ack[used]) {
                if (++used == sizeof ack) return true;
            } else {
                used = byte == ack[0];
            }
        }
        if (xTaskGetTickCount() - sent >= pdMS_TO_TICKS(RETRY_MS)) {
            if (!board_hf_write(connect, sizeof connect)) return false;
            sent = xTaskGetTickCount();
        }
        vTaskDelay(1);
    }
    return false;
}

static void flash_screen(UiStr line, UiStr hint)
{
    lcd_begin();
    draw_header_bar("HF6853", 1, 1);
    lcd_text(2, 16, TR(STR_HF_UPGRADE));
    lcd_text(2, 32, TR(line));
    lcd_text(2, 49, TR(hint));
    lcd_present();
}

static bool confirmed(bool local, bool neutral)
{
    flash_screen(STR_HF_HOLD_MENU, STR_HF_CANCEL);
    if (!local) console_write("WAIT HF MENU 2s 20s\r\n");
    TickType_t start = xTaskGetTickCount(), pressed = start;
    bool held = local;
    while (xTaskGetTickCount() - start < pdMS_TO_TICKS(CONFIRM_MS)) {
        InputEvent event;
        while (input_read_event(&event)) {
            bool clean = !event.ambiguous && !event.resync;
            if (clean && event.keys == KEY_BACK) return false;
            /* A key held before the prompt, a chord or a resync cannot
             * grant permission. Require a fresh press from neutral. */
            held = clean && neutral && event.keys == KEY_MENU &&
                   (TickType_t)(event.at - start) < pdMS_TO_TICKS(CONFIRM_MS);
            neutral = clean && !event.keys;
            pressed = xTaskGetTickCount();
            if (local && !held) return false;
        }
        board_service_rx_flush();
        if (held && xTaskGetTickCount() - pressed >= pdMS_TO_TICKS(HOLD_MS)) return true;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return false;
}

static void run_bridge(bool duplex)
{
    uint32_t count = board_service_rx_count();
    BoardBridgePhase phase = BRIDGE_WAITING;
    TickType_t idle_since = xTaskGetTickCount(), pressed = idle_since;
    bool held = false;
#ifdef HF_BRIDGE_LAB
    Console rx_input = {0};
#endif
    for (;;) {
        InputEvent event;
        TickType_t now = xTaskGetTickCount();
        while (input_read_event(&event)) {
            held = event.keys == KEY_BACK && !event.ambiguous && !event.resync;
            pressed = now;
        }
        uint32_t next = board_service_rx_count();
        BoardBridgePhase current = board_bridge_phase();
        if (next != count || phase != current) {
            if (duplex && phase != current) {
                flash_screen(current == BRIDGE_CONNECT ? STR_HF_CONNECTING :
                             current == BRIDGE_CRC_REPLY ? STR_HF_VERIFY : STR_HF_TRANSFER,
                             STR_HF_KEEP_POWER);
            }
            phase = current;
            count = next;
            idle_since = now;
        }
        bool back = held && now - pressed >= pdMS_TO_TICKS(HOLD_MS);
#ifdef HF_BRIDGE_LAB
        /* Never interpret firmware bytes on the bidirectional link. */
        if (!duplex) {
            uint8_t byte;
            for (unsigned n = 0; n < 128 && board_service_uart_read(&byte); ++n) {
                if (console_receive(&rx_input, byte) == CONSOLE_LINE &&
                    !strcmp(rx_input.line, "hf bridge stop")) {
                    back = true;
                    break;
                }
            }
        }
#endif
        if (!duplex && back) {
            board_uart_bridge(BRIDGE_OFF);
            return;
        }
        /* Only the initial wait, connect-only exchange and final CRC
         * response have a timeout. Flash erase can be silent for seconds. */
        TickType_t idle = now - idle_since;
        bool complete = phase == BRIDGE_CONNECT || phase == BRIDGE_CRC_REPLY;
        bool unused = phase == BRIDGE_WAITING && idle >= pdMS_TO_TICKS(FIRST_BYTE_MS);
        if (duplex && (unused || back || complete) && idle >= pdMS_TO_TICKS(IDLE_MS) &&
            board_bridge_close(count, phase)) return;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

typedef enum { HF_LISTEN, HF_CONFIRMED,
#ifdef HF_BRIDGE_LAB
               HF_LAB_DIRECT,
#endif
} BridgeAccess;

static void start_bridge(bool probe, BridgeAccess access)
{
    bool duplex = access != HF_LISTEN;
    if (!radio_bridge_acquire()) {
        console_write("ERR RF busy, run hf off and wait\r\n");
        return;
    }
    if (duplex) {
        flash_screen(STR_HF_WAIT_HOST, STR_HF_AUTO_BACK);
    } else {
        lcd_begin();
        draw_header_bar("HF6853", 1, 1);
        lcd_text(2, 16, probe ? "BOOT PROBE" : "RX 115200");
        lcd_text(2, 32, probe ? "No erase" : "Hold BACK 2s");
        lcd_text(2, 49, "PTT off");
        lcd_present();
    }
    board_hf_prepare();
    vTaskDelay(pdMS_TO_TICKS(POWER_OFF_MS));
    board_hf_flush();
    board_service_rx_flush();
    const char *result;
    if (probe) {
        result = probe_loader() ? "OK HF BOOT ACK 040E0501E0FC0100\r\n" : "ERR HF BOOT no ACK\r\n";
    } else {
        const char *ready = duplex ? "OK HF BRIDGE FLASH 115200\r\n" : "OK HF BRIDGE RX 115200\r\n";
#ifdef HF_BRIDGE_LAB
        if (access == HF_LAB_DIRECT) ready = "OK HF BRIDGE LAB 115200\r\n";
#endif
        if (board_service_uart_write((const uint8_t *)ready, strlen(ready))) {
            board_uart_bridge(duplex ? BRIDGE_DUPLEX : BRIDGE_RX);
            if (!duplex) board_hf_power(true);
            run_bridge(duplex);
            result = "\r\nOK HF BRIDGE CLOSED\r\n";
        } else {
            result = "ERR HF BRIDGE UART\r\n";
        }
    }
    board_hf_power(false);
    board_service_rx_flush();
    radio_bridge_release();
    console_write(result);
}

#ifdef HF_BRIDGE_LAB
void hf_bridge_lab(void)
{
    start_bridge(false, HF_LAB_DIRECT);
}
#endif

void hf_bridge_read_only(const char *mode)
{
    if (!strcmp(mode, "probe")) start_bridge(true, HF_LISTEN);
    else if (!strcmp(mode, "rx")) start_bridge(false, HF_LISTEN);
    else console_write("ERR usage: hf bridge probe|rx|flash\r\n");
}

void hf_bridge_flash(bool local, bool neutral)
{
    if (confirmed(local, neutral)) {
        start_bridge(false, HF_CONFIRMED);
    } else if (!local) {
        board_service_rx_flush();
        console_write("ERR HF confirmation cancelled or expired\r\n");
    } else {
        return;
    }
    console_write("> ");
}

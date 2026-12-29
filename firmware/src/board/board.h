#ifndef RADIO_BOARD_H
#define RADIO_BOARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    KEY_MENU = 1u << 0, KEY_UP = 1u << 1, KEY_DOWN = 1u << 2, KEY_BACK = 1u << 3,
    KEY_1 = 1u << 4, KEY_2 = 1u << 5, KEY_3 = 1u << 6, KEY_STAR = 1u << 7,
    KEY_4 = 1u << 8, KEY_5 = 1u << 9, KEY_6 = 1u << 10, KEY_0 = 1u << 11,
    KEY_7 = 1u << 12, KEY_8 = 1u << 13, KEY_9 = 1u << 14, KEY_HASH = 1u << 15,
    KEY_SIDE1 = 1u << 16, KEY_SIDE2 = 1u << 17, KEY_FUNCTION = 1u << 18, KEY_PTT = 1u << 19,
    KEY_AMBIGUOUS = 1u << 20
};

typedef enum { BOARD_LED_OFF, BOARD_LED_RX, BOARD_LED_TX } BoardRadioLed;

void board_afsk_start(const uint8_t *tones, unsigned bits);
bool board_afsk_done(void);
void board_afsk_stop(void);
void board_init(void);
bool board_device_uid(uint32_t words[3]);
void board_delay_us(uint32_t us);
uint32_t board_keys(void);
bool board_ptt_pressed(void);
void board_radio_led(BoardRadioLed state);
const char *board_led_pins(void);
void board_swd_enable(bool enabled);
bool board_swd_attached(void);
uint32_t board_boot_elapsed_ms(void);
void board_tx_band(bool uhf);
bool board_battery_mv(uint32_t *mv);
bool board_flash_id(uint8_t id[3]);
bool board_flash_read(const uint8_t id[3], uint32_t address, uint8_t *bytes, size_t size);
bool board_flash_program_page(const uint8_t id[3], uint32_t address, const uint8_t *bytes, size_t size);
bool board_flash_erase_sector(const uint8_t id[3], uint32_t address);
void board_lcd_reset(bool asserted);
void board_lcd_write(bool data, const uint8_t *bytes, size_t size);
void board_backlight(uint8_t level);
void board_bk_bus_enable(void);
void board_bk_write(uint8_t reg, uint16_t value);
uint16_t board_bk_read(uint8_t reg);
void board_route_analog(void);
void board_route_digital(void);
void board_dmr_speaker(bool enabled);
void board_speaker_mute(bool muted);
void board_hf_prepare(void);
void board_hf_power(bool enabled);
bool board_hf_write(const uint8_t *bytes, size_t size);
bool board_hf_read(uint8_t *byte);
typedef struct {
    uint32_t overrun, framing, noise, parity, full, peak;
} BoardUartStats;

BoardUartStats board_hf_uart_stats(void);
uint32_t board_hf_dropped(void);
void board_hf_flush(void);
bool board_status_write(const uint8_t *bytes, size_t size);
void board_service_uart_enable(bool enabled);
bool board_service_uart_read(uint8_t *byte);
bool board_service_uart_write(const uint8_t *bytes, size_t size);
uint32_t board_service_rx_dropped(void);
uint32_t board_service_rx_count(void);
BoardUartStats board_service_uart_stats(void);
void board_service_rx_flush(void);
typedef enum { BRIDGE_OFF, BRIDGE_RX, BRIDGE_DUPLEX } BoardBridgeMode;
void board_uart_bridge(BoardBridgeMode mode);
typedef enum { BRIDGE_WAITING, BRIDGE_CONNECT, BRIDGE_TRANSFER, BRIDGE_CRC_REPLY } BoardBridgePhase;
BoardBridgePhase board_bridge_phase(void);
bool board_bridge_close(uint32_t host_count, BoardBridgePhase phase);

#endif

#include "board.h"
#include "bk4819.h"
#include "spi_nor.h"
#include "FreeRTOS.h"
#include "keypad.h"
#include "task.h"

#include <at32f423.h>

typedef struct {
    gpio_type *port;
    uint16_t mask;
} Pin;

/* Pin assignments cross-checked against the stock GPIO calls and RT-4D pin map. */
#define PIN(port, index) { GPIO##port, GPIO_PINS_##index }
static const Pin lcd_clock = PIN(B, 3);
static const Pin lcd_data = PIN(B, 5);
static const Pin lcd_select = PIN(A, 15);
static const Pin lcd_dc = PIN(B, 4);
static const Pin lcd_reset = PIN(F, 6);
static const Pin backlight = PIN(A, 3);
static const Pin flash_select = PIN(B, 12);
static const Pin console_tx = PIN(A, 11);
static const Pin ptt = PIN(A, 12);
static const Pin red_led = PIN(A, 13);
static const Pin green_led = PIN(A, 14);
static const Pin keys_row[] = { PIN(F, 1), PIN(A, 8), PIN(A, 9), PIN(B, 11) };
/* Logical columns, left to right, confirmed by pressing all three digit rows. */
static const Pin keys_col[] = { PIN(A, 0), PIN(A, 1), PIN(F, 0), PIN(B, 0) };
static const Pin bk_clock = PIN(B, 9);
static const Pin bk_data = PIN(B, 7);
static const Pin bk_select = PIN(B, 8);
static const Pin digital_power = PIN(B, 1);
static const Pin digital_route = PIN(B, 10);
static const Pin digital_audio = PIN(F, 8);
static const Pin speaker_enable = PIN(A, 2);
static const Pin tx_band = PIN(A, 10);

enum {
    UART_BUFFER_SIZE = 1024,
    HF_UART_BAUD = 115200,
    SERVICE_UART_BAUD = 115200,
    BACKLIGHT_PWM_HZ = 4000,
    ADC_POLL_LIMIT = 2000,
    SPI_POLL_LIMIT = 512,
    NOR_POLL_INTERVAL_US = 100,
    NOR_PROGRAM_POLLS = 100,
    NOR_READY_POLLS = 10000
};
static uint8_t received[UART_BUFFER_SIZE];
static volatile uint32_t rx_write;
static volatile uint32_t rx_read;
static volatile uint32_t rx_dropped;
static volatile BoardHfUartStats rx_stats;
static bool adc_ready;
enum { SERVICE_UART_BUFFER_SIZE = 2048 };
static uint8_t service_received[SERVICE_UART_BUFFER_SIZE];
static volatile uint32_t service_rx_write;
static volatile uint32_t service_rx_read;
static volatile uint32_t service_rx_dropped;
static volatile bool service_uart_enabled;
static volatile bool swd_pins_enabled;

static void pin_write(Pin pin, bool high)
{
    if (high) {
        pin.port->scr = pin.mask;
    } else {
        pin.port->clr = pin.mask;
    }
}

static bool pin_high(Pin pin)
{
    return (pin.port->idt & pin.mask) != 0;
}

static void pin_mode(Pin pin, gpio_mode_type mode, gpio_pull_type pull, gpio_output_type drive)
{
    gpio_init_type init;
    gpio_default_para_init(&init);
    init.gpio_pins = pin.mask;
    init.gpio_mode = mode;
    init.gpio_pull = pull;
    init.gpio_out_type = drive;
    gpio_init(pin.port, &init);
}

static void output(Pin pin, bool high)
{
    pin_write(pin, high);
    pin_mode(pin, GPIO_MODE_OUTPUT, GPIO_PULL_NONE, GPIO_OUTPUT_PUSH_PULL);
}

void board_delay_us(uint32_t us)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t cycles = (system_core_clock / 1000000u) * us;
    while ((uint32_t)(DWT->CYCCNT - start) < cycles) {
    }
}

static void init_battery(void)
{
    const Pin battery = PIN(B, 2);
    pin_mode(battery, GPIO_MODE_ANALOG, GPIO_PULL_NONE, GPIO_OUTPUT_PUSH_PULL);
    adc_reset();
    adc_common_config_type common;
    adc_common_default_para_init(&common);
    common.div = ADC_HCLK_DIV_4;
    adc_common_config(&common);

    adc_base_config_type init;
    adc_base_default_para_init(&init);
    init.ordinary_channel_length = 1;
    adc_base_config(ADC1, &init);
    adc_ordinary_channel_set(ADC1, ADC_CHANNEL_20, 1, ADC_SAMPLETIME_47_5);
    adc_enable(ADC1, TRUE);
    board_delay_us(100);
    adc_calibration_init(ADC1);
    for (unsigned i = 0; adc_calibration_init_status_get(ADC1) != RESET; ++i) {
        if (i == ADC_POLL_LIMIT) {
            return;
        }
        board_delay_us(1);
    }
    adc_calibration_start(ADC1);
    for (unsigned i = 0; adc_calibration_status_get(ADC1) != RESET; ++i) {
        if (i == ADC_POLL_LIMIT) {
            return;
        }
        board_delay_us(1);
    }
    adc_ready = true;
}

static void init_flash(void)
{
    output(flash_select, true);
    spi_i2s_reset(SPI2);
    const Pin pins = {GPIOB, GPIO_PINS_13 | GPIO_PINS_14 | GPIO_PINS_15};
    pin_mode(pins, GPIO_MODE_MUX, GPIO_PULL_UP, GPIO_OUTPUT_PUSH_PULL);
    for (unsigned index = GPIO_PINS_SOURCE13; index <= GPIO_PINS_SOURCE15; ++index) {
        gpio_pin_mux_config(GPIOB, (gpio_pins_source_type)index, GPIO_MUX_5);
    }
    spi_init_type init;
    spi_default_para_init(&init);
    init.master_slave_mode = SPI_MODE_MASTER;
    init.mclk_freq_division = SPI_MCLK_DIV_8;
    init.cs_mode_selection = SPI_CS_SOFTWARE_MODE;
    spi_init(SPI2, &init);
    spi_software_cs_internal_level_set(SPI2, SPI_SWCS_INTERNAL_LEVEL_HIGHT);
    spi_enable(SPI2, TRUE);
}

void board_init(void)
{
    extern uint32_t radio_vectors;
    SystemInit();
    SCB->VTOR = (uint32_t)&radio_vectors;
    __DSB();
    __ISB();
    system_core_clock_update();
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOF_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_ADC1_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_SPI2_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_USART3_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR9_PERIPH_CLOCK, TRUE);

    board_swd_enable(true);
    output(lcd_clock, true);
    output(lcd_data, false);
    output(lcd_select, true);
    output(lcd_dc, false);
    output(lcd_reset, true);
    output(digital_power, false);
    output(digital_route, true);
    output(digital_audio, false);
    output(speaker_enable, false);
    for (size_t i = 0; i < 4; ++i) {
        pin_write(keys_col[i], true);
        pin_mode(keys_col[i], GPIO_MODE_OUTPUT, GPIO_PULL_UP, GPIO_OUTPUT_OPEN_DRAIN);
        pin_mode(keys_row[i], GPIO_MODE_INPUT, GPIO_PULL_UP, GPIO_OUTPUT_PUSH_PULL);
    }
    pin_mode(ptt, GPIO_MODE_INPUT, GPIO_PULL_UP, GPIO_OUTPUT_PUSH_PULL);
    crm_periph_clock_enable(CRM_USART6_PERIPH_CLOCK, TRUE);
    usart_reset(USART6);
    gpio_pin_mux_config(GPIOA, GPIO_PINS_SOURCE11, GPIO_MUX_8);
    pin_mode(console_tx, GPIO_MODE_MUX, GPIO_PULL_NONE, GPIO_OUTPUT_PUSH_PULL);
    usart_init(USART6, SERVICE_UART_BAUD, USART_DATA_8BITS, USART_STOP_1_BIT);
    usart_transmitter_enable(USART6, TRUE);
    usart_enable(USART6, TRUE);

    output(backlight, false);
    crm_periph_reset(CRM_TMR9_PERIPH_RESET, TRUE);
    crm_periph_reset(CRM_TMR9_PERIPH_RESET, FALSE);
    uint32_t period = system_core_clock / BACKLIGHT_PWM_HZ;
    TMR9->pr_bit.pr = period - 1u;
    TMR9->c2dt_bit.c2dt = 0;
    TMR9->cm1_output_bit.c2octrl = TMR_OUTPUT_CONTROL_PWM_MODE_A;
    TMR9->cctrl_bit.c2en = 1;
    TMR9->swevt_bit.ovfswtr = 1;
    TMR9->ctrl1_bit.tmren = 1;
    TMR9->brk_bit.oen = 1;
    gpio_pin_mux_config(GPIOA, GPIO_PINS_SOURCE3, GPIO_MUX_3);
    pin_mode(backlight, GPIO_MODE_MUX, GPIO_PULL_NONE, GPIO_OUTPUT_PUSH_PULL);

    init_flash();
}

static uint8_t keypad_rows(void)
{
    uint8_t rows = 0;
    for (unsigned row = 0; row < 4; ++row) {
        if (!pin_high(keys_row[row])) {
            rows |= 1u << row;
        }
    }
    return rows;
}

static void keypad_drive_column(unsigned col, bool released)
{
    pin_write(keys_col[col], released);
}

uint32_t board_keys(void)
{
    const KeypadIo io = {keypad_rows, keypad_drive_column, board_delay_us};
    uint32_t keys = keypad_scan(io);
    return keys | (board_ptt_pressed() ? KEY_PTT : 0u);
}

bool board_ptt_pressed(void)
{
    return !service_uart_enabled && !pin_high(ptt);
}

void board_swd_enable(bool enabled)
{
    if (enabled == swd_pins_enabled) {
        return;
    }
    enum { SWDIO_SHIFT = 2 * GPIO_PINS_SOURCE13, SWCLK_SHIFT = 2 * GPIO_PINS_SOURCE14 };
    const uint32_t field_mask = (3u << SWDIO_SHIFT) | (3u << SWCLK_SHIFT);
    uint32_t mode;
    uint32_t pull;
    if (enabled) {
        gpio_pin_mux_config(GPIOA, GPIO_PINS_SOURCE13, GPIO_MUX_0);
        gpio_pin_mux_config(GPIOA, GPIO_PINS_SOURCE14, GPIO_MUX_0);
        mode = GPIO_MODE_MUX;
        pull = (GPIO_PULL_UP << SWDIO_SHIFT) | (GPIO_PULL_DOWN << SWCLK_SHIFT);
    } else {
        /* Stock 0x08014AE8 drives both LED pins low with no pull. */
        GPIOA->clr = red_led.mask | green_led.mask;
        mode = GPIO_MODE_OUTPUT;
        pull = 0;
    }
    GPIOA->omode &= ~(uint32_t)(red_led.mask | green_led.mask);
    GPIOA->pull = (GPIOA->pull & ~field_mask) | pull;
    GPIOA->cfgr = (GPIOA->cfgr & ~field_mask) | (mode << SWDIO_SHIFT) | (mode << SWCLK_SHIFT);
    swd_pins_enabled = enabled;
}

bool board_swd_attached(void)
{
    return (CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) != 0;
}

uint32_t board_boot_elapsed_ms(void)
{
    return DWT->CYCCNT / (system_core_clock / 1000u);
}

void board_radio_led(BoardRadioLed state)
{
    if (swd_pins_enabled) {
        return;
    }
    uint32_t lit = state == BOARD_LED_TX ? red_led.mask : state == BOARD_LED_RX ? green_led.mask : 0u;
    GPIOA->clr = (red_led.mask | green_led.mask) & ~lit;
    if (lit) {
        GPIOA->scr = lit;
    }
}

void board_tx_band(bool uhf)
{
    output(tx_band, !uhf);
}

bool board_battery_mv(uint32_t *mv)
{
    if (!adc_ready) {
        init_battery();
        if (!adc_ready) {
            return false;
        }
    }
    adc_flag_clear(ADC1, ADC_OCCE_FLAG);
    adc_ordinary_software_trigger_enable(ADC1, TRUE);
    for (unsigned i = 0; i < ADC_POLL_LIMIT; ++i) {
        if (adc_flag_get(ADC1, ADC_OCCE_FLAG) != RESET) {
            /* Stock 0x08010910 uses 4 * sample / 66 in tenth-volts. */
            *mv = 400u * adc_ordinary_conversion_data_get(ADC1) / 66u;
            return true;
        }
        board_delay_us(1);
    }
    return false;
}

static bool flash_byte(uint8_t output_byte, uint8_t *input_byte)
{
    for (unsigned i = 0; i < SPI_POLL_LIMIT; ++i) {
        if (spi_i2s_flag_get(SPI2, SPI_I2S_TDBE_FLAG) != RESET) {
            spi_i2s_data_transmit(SPI2, output_byte);
            for (unsigned wait = 0; wait < SPI_POLL_LIMIT; ++wait) {
                if (spi_i2s_flag_get(SPI2, SPI_I2S_RDBF_FLAG) != RESET) {
                    *input_byte = (uint8_t)spi_i2s_data_receive(SPI2);
                    return true;
                }
            }
            break;
        }
    }
    return false;
}

static bool flash_capacity_valid(const uint8_t id[3])
{
    return id[NOR_ID_CAPACITY] >= NOR_MIN_CAPACITY_BITS && id[NOR_ID_CAPACITY] <= NOR_MAX_CAPACITY_BITS;
}

bool board_flash_id(uint8_t id[3])
{
    uint8_t ignored;
    pin_write(flash_select, false);
    bool ok = flash_byte(NOR_READ_ID, &ignored);
    for (size_t i = 0; i < 3 && ok; ++i) {
        ok = flash_byte(NOR_DUMMY_BYTE, &id[i]);
    }
    pin_write(flash_select, true);
    return ok && id[0] != 0 && id[0] != UINT8_MAX && flash_capacity_valid(id);
}

static bool flash_range(const uint8_t id[3], uint32_t address, size_t size)
{
    if (!flash_capacity_valid(id)) {
        return false;
    }
    uint32_t capacity = 1u << id[NOR_ID_CAPACITY];
    return address < capacity && size <= capacity - address;
}

static bool flash_address(uint8_t command, uint32_t address, bool address32)
{
    uint8_t ignored;
    bool ok = flash_byte(command, &ignored);
    for (int shift = address32 ? 24 : 16; shift >= 0 && ok; shift -= 8) {
        ok = flash_byte((uint8_t)(address >> shift), &ignored);
    }
    return ok;
}

bool board_flash_read(const uint8_t id[3], uint32_t address, uint8_t *bytes, size_t size)
{
    if (!flash_range(id, address, size)) {
        return false;
    }
    bool address32 = id[NOR_ID_CAPACITY] > NOR_ADDRESS_BITS_3B;
    pin_write(flash_select, false);
    bool ok = flash_address(address32 ? NOR_READ_4B : NOR_READ_3B, address, address32);
    for (size_t i = 0; i < size && ok; ++i) {
        ok = flash_byte(NOR_DUMMY_BYTE, &bytes[i]);
    }
    pin_write(flash_select, true);
    return ok;
}

static bool flash_status(uint8_t *status)
{
    uint8_t ignored;
    pin_write(flash_select, false);
    bool ok = flash_byte(NOR_READ_STATUS, &ignored) && flash_byte(NOR_DUMMY_BYTE, status);
    pin_write(flash_select, true);
    return ok;
}

static bool flash_wait_ready(unsigned waits, uint8_t *status)
{
    do {
        if (!flash_status(status)) {
            return false;
        }
        if (!(*status & NOR_STATUS_BUSY)) {
            return true;
        }
        board_delay_us(NOR_POLL_INTERVAL_US);
    } while (--waits);
    return false;
}

static bool flash_write_enable(void)
{
    uint8_t status;
    if (!flash_wait_ready(NOR_READY_POLLS, &status)) {
        return false;
    }
    uint8_t ignored;
    pin_write(flash_select, false);
    bool ok = flash_byte(NOR_WRITE_ENABLE, &ignored);
    pin_write(flash_select, true);
    return ok && flash_status(&status) && (status & (NOR_STATUS_BUSY | NOR_STATUS_WEL)) == NOR_STATUS_WEL;
}

bool board_flash_program_page(const uint8_t id[3], uint32_t address, const uint8_t *bytes, size_t size)
{
    if (!size || size > NOR_PAGE_SIZE - (address % NOR_PAGE_SIZE) ||
        !flash_range(id, address, size) || !flash_write_enable()) {
        return false;
    }
    bool address32 = id[NOR_ID_CAPACITY] > NOR_ADDRESS_BITS_3B;
    uint8_t ignored, status;
    pin_write(flash_select, false);
    bool ok = flash_address(address32 ? NOR_PROGRAM_4B : NOR_PROGRAM_3B, address, address32);
    for (size_t i = 0; i < size && ok; ++i) {
        ok = flash_byte(bytes[i], &ignored);
    }
    pin_write(flash_select, true);
    bool ready = flash_wait_ready(NOR_PROGRAM_POLLS, &status);
    return ok && ready && !(status & NOR_STATUS_WEL);
}

bool board_flash_erase_sector(const uint8_t id[3], uint32_t address)
{
    if ((address % NOR_SECTOR_SIZE) || !flash_range(id, address, NOR_SECTOR_SIZE) ||
        !flash_write_enable()) {
        return false;
    }
    bool address32 = id[NOR_ID_CAPACITY] > NOR_ADDRESS_BITS_3B;
    uint8_t status;
    pin_write(flash_select, false);
    bool ok = flash_address(address32 ? NOR_ERASE_4K_4B : NOR_ERASE_4K_3B, address, address32);
    pin_write(flash_select, true);
    bool ready = flash_wait_ready(NOR_READY_POLLS, &status);
    return ok && ready && !(status & NOR_STATUS_WEL);
}

void board_lcd_reset(bool asserted)
{
    pin_write(lcd_reset, !asserted);
}

void board_lcd_write(bool data, const uint8_t *bytes, size_t size)
{
    pin_write(lcd_dc, data);
    for (size_t i = 0; i < size; ++i) {
        pin_write(lcd_select, false);
        board_delay_us(1);
        for (uint8_t bit = 0x80; bit; bit >>= 1) {
            pin_write(lcd_clock, false);
            pin_write(lcd_data, bytes[i] & bit);
            board_delay_us(1);
            pin_write(lcd_clock, true);
            board_delay_us(1);
        }
        pin_write(lcd_select, true);
        board_delay_us(1);
    }
}

void board_backlight(uint8_t level)
{
    /* Stock 0x08014B70 uses compare levels on an eight-bit PWM period. */
    static const uint8_t duty[] = {0, 5, 30, 100, 255};
    uint8_t compare = level < sizeof duty ? duty[level] : 0;
    TMR9->c2dt_bit.c2dt = (TMR9->pr_bit.pr + 1u) * compare / 256u;
}

static void bk_byte(uint8_t byte)
{
    for (uint8_t bit = 0x80; bit; bit >>= 1) {
        pin_write(bk_clock, false);
        pin_write(bk_data, byte & bit);
        board_delay_us(2);
        pin_write(bk_clock, true);
        board_delay_us(2);
    }
}

void board_bk_bus_enable(void)
{
    output(bk_clock, true);
    output(bk_data, true);
    output(bk_select, true);
}

void board_bk_write(uint8_t reg, uint16_t value)
{
    pin_write(bk_select, false);
    bk_byte(reg);
    bk_byte((uint8_t)(value >> 8));
    bk_byte((uint8_t)value);
    pin_write(bk_select, true);
}

uint16_t board_bk_read(uint8_t reg)
{
    pin_write(bk_clock, false);
    pin_write(bk_select, false);
    bk_byte(reg | BK_READ_FLAG);
    pin_mode(bk_data, GPIO_MODE_INPUT, GPIO_PULL_NONE, GPIO_OUTPUT_PUSH_PULL);
    pin_write(bk_clock, false);
    board_delay_us(2);
    uint16_t value = 0;
    for (unsigned i = 0; i < 16; ++i) {
        pin_write(bk_clock, true);
        value = (uint16_t)((value << 1) | pin_high(bk_data));
        board_delay_us(2);
        pin_write(bk_clock, false);
        board_delay_us(2);
    }
    pin_write(bk_select, true);
    pin_write(bk_clock, true);
    output(bk_data, true);
    return value;
}

void board_speaker_mute(bool muted)
{
    /* Stock speaker arbitration sets PA2 when audio is active (0x08014C82). */
    output(speaker_enable, !muted);
}

void board_route_analog(void)
{
    pin_write(digital_route, false);
    pin_write(digital_audio, true);
}

void board_dmr_speaker(bool enabled)
{
    if (enabled) {
        pin_write(digital_audio, true);
        board_speaker_mute(false);
    } else {
        board_speaker_mute(true);
        pin_write(digital_audio, false);
    }
}

void board_route_digital(void)
{
    pin_write(digital_audio, false);
    board_bk_write(BK_REG_RESET, BK_RESET_ASSERT);
    vTaskDelay(pdMS_TO_TICKS(10) + 1);
    const Pin bk_bus = {GPIOB, GPIO_PINS_7 | GPIO_PINS_8 | GPIO_PINS_9};
    pin_mode(bk_bus, GPIO_MODE_INPUT, GPIO_PULL_NONE, GPIO_OUTPUT_PUSH_PULL);
    pin_write(digital_route, true);
}

void board_hf_prepare(void)
{
    /* GPIO/BK preamble from 0x0801D860(0), before setting PB1 at 0x08007F26. */
    pin_write(digital_audio, false);
    board_bk_bus_enable();
    board_route_digital();

    const Pin uart = {GPIOA, GPIO_PINS_6 | GPIO_PINS_7};
    pin_mode(uart, GPIO_MODE_MUX, GPIO_PULL_UP, GPIO_OUTPUT_PUSH_PULL);
    gpio_pin_mux_config(GPIOA, GPIO_PINS_SOURCE6, GPIO_MUX_8);
    gpio_pin_mux_config(GPIOA, GPIO_PINS_SOURCE7, GPIO_MUX_7);
    usart_reset(USART3);
    usart_init(USART3, HF_UART_BAUD, USART_DATA_8BITS, USART_STOP_1_BIT);
    usart_transmitter_enable(USART3, TRUE);
    usart_receiver_enable(USART3, TRUE);
    usart_interrupt_enable(USART3, USART_RDBF_INT, TRUE);
    /* Receive one byte every 87 us. Run above the FreeRTOS BASEPRI mask.
     * USART3_IRQHandler must never call the kernel, including FromISR APIs. */
    NVIC_SetPriority(USART3_IRQn, (configMAX_SYSCALL_INTERRUPT_PRIORITY >> (8 - configPRIO_BITS)) - 1u);
    NVIC_EnableIRQ(USART3_IRQn);
    usart_enable(USART3, TRUE);
}

void board_hf_power(bool enabled)
{
    if (enabled) {
        rx_read = rx_write;
    }
    pin_write(digital_power, enabled);
}

static bool uart_wait(usart_type *uart, uint32_t flag)
{
    uint32_t timeout_cycles = system_core_clock / 500u;
    uint32_t start = DWT->CYCCNT;
    while (usart_flag_get(uart, flag) == RESET) {
        if (DWT->CYCCNT - start >= timeout_cycles) {
            return false;
        }
    }
    return true;
}

static bool uart_write(usart_type *uart, const uint8_t *bytes, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        if (!uart_wait(uart, USART_TDBE_FLAG)) {
            return false;
        }
        usart_data_transmit(uart, bytes[i]);
    }
    return !size || uart_wait(uart, USART_TDC_FLAG);
}

bool board_hf_write(const uint8_t *bytes, size_t size)
{
    return uart_write(USART3, bytes, size);
}

bool board_hf_read(uint8_t *byte)
{
    uint32_t position = rx_read;
    if (position == rx_write) {
        return false;
    }
    __DMB();
    *byte = received[position & (UART_BUFFER_SIZE - 1u)];
    __DMB();
    rx_read = position + 1;
    return true;
}

BoardHfUartStats board_hf_uart_stats(void)
{
    BoardHfUartStats stats;
    uint32_t before;
    do {
        before = rx_dropped;
        stats = rx_stats;
    } while (before != rx_dropped);
    return stats;
}

uint32_t board_hf_dropped(void)
{
    return rx_dropped;
}

void board_hf_flush(void)
{
    rx_read = rx_write;
}

void USART3_IRQHandler(void)
{
    uint32_t status = USART3->sts;
    uint32_t errors = USART_PERR_FLAG | USART_FERR_FLAG | USART_NERR_FLAG | USART_ROERR_FLAG;
    if (status & (USART_RDBF_FLAG | errors)) {
        uint8_t byte = (uint8_t)usart_data_receive(USART3);
        uint32_t position = rx_write;
        uint32_t used = position - rx_read;
        if (status & errors) {
            /* Several flags can belong to the same discarded receive event. */
            if (status & USART_ROERR_FLAG) ++rx_stats.overrun;
            if (status & USART_FERR_FLAG) ++rx_stats.framing;
            if (status & USART_NERR_FLAG) ++rx_stats.noise;
            if (status & USART_PERR_FLAG) ++rx_stats.parity;
            ++rx_dropped;
        } else if (used >= UART_BUFFER_SIZE) {
            ++rx_stats.full;
            ++rx_dropped;
        } else {
            if (used + 1u > rx_stats.peak) {
                rx_stats.peak = used + 1u;
            }
            received[position & (UART_BUFFER_SIZE - 1u)] = byte;
            __DMB();
            rx_write = position + 1;
        }
    }
}

void board_service_uart_enable(bool enabled)
{
    if (enabled) {
        service_rx_read = 0;
        service_rx_write = 0;
        service_rx_dropped = 0;
        /* Service mode switches the shared PTT pin to USART6 RX. */
        gpio_pin_mux_config(GPIOA, GPIO_PINS_SOURCE12, GPIO_MUX_8);
        pin_mode(ptt, GPIO_MODE_MUX, GPIO_PULL_UP, GPIO_OUTPUT_PUSH_PULL);
        (void)USART6->sts;
        (void)USART6->dt;
        service_uart_enabled = true;
        usart_receiver_enable(USART6, TRUE);
        usart_interrupt_enable(USART6, USART_RDBF_INT, TRUE);
        NVIC_ClearPendingIRQ(USART6_IRQn);
        NVIC_SetPriority(USART6_IRQn, 6);
        NVIC_EnableIRQ(USART6_IRQn);
    } else {
        NVIC_DisableIRQ(USART6_IRQn);
        usart_interrupt_enable(USART6, USART_RDBF_INT, FALSE);
        usart_receiver_enable(USART6, FALSE);
        pin_mode(ptt, GPIO_MODE_INPUT, GPIO_PULL_UP, GPIO_OUTPUT_PUSH_PULL);
        service_uart_enabled = false;
    }
}

bool board_status_write(const uint8_t *bytes, size_t size)
{
    return !service_uart_enabled && uart_write(USART6, bytes, size);
}

bool board_service_uart_read(uint8_t *byte)
{
    uint32_t read = service_rx_read;
    if (read == service_rx_write) {
        return false;
    }
    __DMB();
    *byte = service_received[read & (SERVICE_UART_BUFFER_SIZE - 1u)];
    __DMB();
    service_rx_read = read + 1;
    return true;
}

bool board_service_uart_write(const uint8_t *bytes, size_t size)
{
    return service_uart_enabled && uart_write(USART6, bytes, size);
}

uint32_t board_service_rx_dropped(void)
{
    return service_rx_dropped;
}

void board_service_rx_flush(void)
{
    service_rx_read = service_rx_write;
}

void USART6_IRQHandler(void)
{
    uint32_t status = USART6->sts;
    uint32_t errors = USART_PERR_FLAG | USART_FERR_FLAG | USART_NERR_FLAG | USART_ROERR_FLAG;
    if (status & (USART_RDBF_FLAG | errors)) {
        uint8_t byte = (uint8_t)usart_data_receive(USART6);
        uint32_t write = service_rx_write;
        if (!(status & errors) && write - service_rx_read < SERVICE_UART_BUFFER_SIZE) {
            service_received[write & (SERVICE_UART_BUFFER_SIZE - 1u)] = byte;
            __DMB();
            service_rx_write = write + 1;
        } else {
            ++service_rx_dropped;
        }
    }
}

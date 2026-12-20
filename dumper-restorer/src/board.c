#include "dumper.h"

#include <at32f423.h>
#include <at32f423_crm.h>
#include <at32f423_gpio.h>
#include <at32f423_spi.h>
#include <at32f423_usart.h>
#include <at32f423_wdt.h>

enum { CORE_HZ = 8000000, NOR_CS = 1u << 12, GREEN_LED = 1u << 14 };
static struct {
    uint32_t ms;
    uint32_t last_read;
    uint32_t nor_size;
    uint8_t flashing;
} state;

extern int load_byte(uint32_t address);

static __attribute__((noinline)) void led_mode(uint32_t mode)
{
    GPIOA->clr = GREEN_LED;
    GPIOA->cfgr = (GPIOA->cfgr & ~(3u << 28)) | (mode << 28);
}

static uint32_t clock_ms(void)
{
    if (SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) {
        uint32_t now = ++state.ms;
        WDT->cmd = WDT_CMD_RELOAD;
        if (state.flashing) {
            if (now - state.last_read >= 900u) {
                led_mode(2u);
                state.flashing = 0;
            } else if (now & 256u) {
                GPIOA->scr = GREEN_LED;
            } else {
                GPIOA->clr = GREEN_LED;
            }
        }
    }
    return state.ms;
}

static int wait_flag(const volatile uint32_t *reg, uint32_t mask, uint32_t limit)
{
    uint32_t start = clock_ms();
    while (!(*reg & mask)) {
        if (clock_ms() - start >= limit) {
            return -1;
        }
    }
    return 0;
}

static __attribute__((noinline)) void pins(gpio_type *gpio, uint32_t mask, uint32_t channels, uint32_t mux)
{
    gpio->muxh = (gpio->muxh & ~channels) | mux;
    gpio->cfgr = (gpio->cfgr & ~mask) | (mask & 0xaaaaaaaau);
    gpio->pull &= ~mask;
}

static int spi_byte(unsigned value)
{
    if (wait_flag(&SPI2->sts, SPI_I2S_TDBE_FLAG, 5u) < 0) {
        return -1;
    }
    SPI2->dt = value;
    if (wait_flag(&SPI2->sts, SPI_I2S_RDBF_FLAG, 5u) < 0) {
        return -1;
    }
    return (uint8_t)SPI2->dt;
}

void board_init(DumpInfo *info)
{
    CRM->ctrl |= 1u;
    while (!(CRM->ctrl & 2u)) {}
    CRM->cfg &= ~0xfcf3u; /* Switch to HICK and clear ahbdiv/apb1div/apb2div. */
    while (CRM->cfg & 0xcu) {}
    CRM->misc1 &= ~(1u << 12);
    CRM->misc2 &= ~(7u << 16);
    CRM->ahben1 |= 3u;
    CRM->apb1en |= 1u << 14;
    CRM->apb2en |= 1u << 5;
    (void)CRM->apb2en;
    CRM->apb1rst = 1u << 14;
    CRM->apb1rst = 0;
    CRM->apb2rst = 1u << 5;
    CRM->apb2rst = 0;

    /* Keep the speaker and digital baseband off. */
    GPIOA->clr = 1u << 2;
    GPIOB->clr = 1u << 1;
    GPIOB->scr = NOR_CS;
    GPIOB->omode &= ~((1u << 1) | NOR_CS);
    pins(GPIOB, 0xfc000000u, 0xfff00000u, 0x55500000u); /* PB13–15, SPI2 AF5 */
    GPIOB->cfgr = (GPIOB->cfgr & ~((3u << 2) | (3u << 24))) | (1u << 2) | (1u << 24);
    pins(GPIOA, 0x03c00000u, 0x000ff000u, 0x00088000u); /* PA11/12, USART6 AF8 */
    GPIOA->cfgr = (GPIOA->cfgr & ~(3u << 4)) | (1u << 4);
    GPIOA->muxh &= ~(0xfu << 24); /* PA14 AF0 is SWCLK. */
    GPIOA->pull |= 1u << 24;
    GPIOA->omode &= ~((1u << 2) | (1u << 11) | GREEN_LED);
    USART6->baudr = (CORE_HZ + 57600u) / 115200u;
    USART6->ctrl1 = (1u << 13) | (1u << 3) | (1u << 2);
    /* Mode 0, 8 bits, master, /8, software CS high internally. PB12 drives the chip. */
    SPI2->ctrl1 = 0x354u;

    SysTick->LOAD = CORE_HZ / 1000u - 1u;
    SysTick->VAL = 0;
    SysTick->CTRL = SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_CLKSOURCE_Msk;

    const volatile uint32_t *sig = (const volatile uint32_t *)0x1ffff7e0u;
    unsigned kib = (uint16_t)sig[0];
    info->main_size = (kib == 64 || kib == 128 || kib == 256) ? kib * 1024u : 0;
    info->boot_size = 20u * 1024u;
    info->user_size = 512;
    for (unsigned i = 0; i < 3; ++i) {
        info->uid[i] = sig[2 + i];
    }
    GPIOB->clr = NOR_CS;
    int ok = spi_byte(0x9f);
    uint8_t id[3];
    for (unsigned i = 0; i < 3; ++i) {
        int v = spi_byte(0xff);
        if (v < 0) {
            ok = -1;
        }
        id[i] = (uint8_t)v;
    }
    GPIOB->scr = NOR_CS;
    info->jedec_id = ((uint32_t)id[0] << 16) | ((uint32_t)id[1] << 8) | id[2];
    if (ok >= 0 && (uint8_t)(id[0] - 1u) < 254u && (uint8_t)(id[1] - 1u) < 254u &&
        id[2] >= 0x14u && id[2] <= 0x1au) {
        state.nor_size = 1u << id[2];
    }
    info->nor_size = state.nor_size;
    led_progress();
}

int uart_get(void)
{
    uint32_t start = clock_ms();
    do {
        uint32_t flags = USART6->sts;
        if (flags & 0x2fu) {
            uint8_t value = (uint8_t)USART6->dt;
            return (flags & 0xfu) ? -1 : value;
        }
    } while (clock_ms() - start < 100u);
    return -1;
}

int uart_put(const void *data, size_t size)
{
    const uint8_t *bytes = data;
    while (size--) {
        if (wait_flag(&USART6->sts, USART_TDBE_FLAG, 100u) < 0) {
            return -1;
        }
        USART6->dt = *bytes++;
    }
    return 0;
}

void led_progress(void)
{
    state.last_read = clock_ms();
    if (!state.flashing) {
        led_mode(1u);
        state.flashing = 1;
    }
}

int board_read(uint8_t region, uint32_t offset, uint8_t *data, size_t size)
{
    if (region != SPI_NOR) {
        uint32_t address = (region == MAIN_FLASH ? 0x08000000u :
                            region == BOOT_ROM ? 0x1fffa400u : 0x1ffff800u) + offset;
        while (size--) {
            int value = load_byte(address++);
            if (value < 0) {
                return -1;
            }
            *data++ = (uint8_t)value;
        }
        return 0;
    }
    int shift = state.nor_size > (1u << 24) ? 24 : 16;
    GPIOB->clr = NOR_CS;
    int value = spi_byte(shift == 24 ? 0x13 : 0x03);
    for (; shift >= 0 && value >= 0; shift -= 8) {
        value = spi_byte((uint8_t)(offset >> shift));
    }
    while (size-- && value >= 0) {
        value = spi_byte(0xff);
        *data++ = (uint8_t)value;
    }
    GPIOB->scr = NOR_CS;
    return value < 0 ? -1 : 0;
}

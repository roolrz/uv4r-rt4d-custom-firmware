#include "dumper.h"

#include <at32f423.h>
#include <at32f423_crm.h>
#include <at32f423_gpio.h>
#include <at32f423_spi.h>
#include <at32f423_usart.h>
#include <at32f423_wdt.h>

enum { CORE_HZ = 8000000, NOR_CS = 1u << 12, GREEN_LED = 1u << 14 };
static uint32_t ms;
static uint32_t last_read;
static uint32_t nor_size;
static int flashing;

extern int load_byte(uint32_t address);

static uint32_t clock_ms(void)
{
    if (SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) {
        ++ms;
        WDT->cmd = WDT_CMD_RELOAD;
        if (flashing) {
            if (ms - last_read >= 900u) {
                GPIOA->clr = GREEN_LED;
                GPIOA->cfgr = (GPIOA->cfgr & ~(3u << 28)) | (2u << 28);
                flashing = 0;
            } else if (ms & 256u) {
                GPIOA->scr = GREEN_LED;
            } else {
                GPIOA->clr = GREEN_LED;
            }
        }
    }
    return ms;
}

static void pins(gpio_type *gpio, uint32_t mask, uint32_t channels, uint32_t mux)
{
    gpio->muxh = (gpio->muxh & ~channels) | mux;
    gpio->cfgr = (gpio->cfgr & ~mask) | (mask & 0xaaaaaaaau);
    gpio->pull &= ~mask;
}

static int spi_byte(unsigned value)
{
    uint32_t start = clock_ms();
    while (!(SPI2->sts & SPI_I2S_TDBE_FLAG)) {
        if (clock_ms() - start >= 5) {
            return -1;
        }
    }
    SPI2->dt = value;
    while (!(SPI2->sts & SPI_I2S_RDBF_FLAG)) {
        if (clock_ms() - start >= 5) {
            return -1;
        }
    }
    return (uint8_t)SPI2->dt;
}

void board_init(DumpInfo *info)
{
    CRM->ctrl_bit.hicken = 1;
    while (!CRM->ctrl_bit.hickstbl) {}
    CRM->cfg_bit.sclksel = CRM_SCLK_HICK;
    while (CRM->cfg_bit.sclksts != CRM_SCLK_HICK) {}
    CRM->misc1_bit.hickdiv = 0;
    CRM->misc2_bit.hick_to_sclk_div = 0;
    CRM->cfg_bit.ahbdiv = 0;
    CRM->cfg_bit.apb1div = 0;
    CRM->cfg_bit.apb2div = 0;
    CRM->ahben1 |= 3u;
    CRM->apb1en |= 1u << 14;
    CRM->apb2en |= 1u << 5;
    (void)CRM->apb2en;
    CRM->apb1rst |= 1u << 14;
    CRM->apb1rst &= ~(1u << 14);
    CRM->apb2rst |= 1u << 5;
    CRM->apb2rst &= ~(1u << 5);

    /* Keep the speaker and digital baseband off. */
    GPIOA->clr = 1u << 2;
    GPIOA->cfgr = (GPIOA->cfgr & ~(3u << 4)) | (1u << 4);
    GPIOB->clr = 1u << 1;
    GPIOB->scr = NOR_CS;
    GPIOB->cfgr = (GPIOB->cfgr & ~((3u << 2) | (3u << 24))) | (1u << 2) | (1u << 24);
    GPIOB->omode &= ~((1u << 1) | NOR_CS);
    pins(GPIOB, 0xfc000000u, 0xfff00000u, 0x55500000u); /* PB13–15, SPI2 AF5 */
    pins(GPIOA, 0x03c00000u, 0x000ff000u, 0x00088000u); /* PA11/12, USART6 AF8 */
    GPIOA->muxh &= ~(0xfu << 24); /* PA14 AF0 is SWCLK. */
    GPIOA->pull |= 1u << 24;
    GPIOA->omode &= ~((1u << 2) | (1u << 11));
    USART6->baudr = (CORE_HZ + 57600u) / 115200u;
    USART6->ctrl1 = (1u << 13) | (1u << 3) | (1u << 2);
    /* Mode 0, 8 bits, master, /8, software CS high internally. PB12 drives the chip. */
    SPI2->ctrl1 = 0x354u;

    SysTick->LOAD = CORE_HZ / 1000u - 1u;
    SysTick->VAL = 0;
    SysTick->CTRL = SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_CLKSOURCE_Msk;

    unsigned kib = *(volatile const uint16_t *)0x1ffff7e0u;
    info->main_size = (kib == 64 || kib == 128 || kib == 256) ? kib * 1024u : 0;
    info->boot_size = 20u * 1024u;
    info->user_size = 512;
    const volatile uint32_t *uid = (const volatile uint32_t *)0x1ffff7e8u;
    for (unsigned i = 0; i < 3; ++i) {
        info->uid[i] = uid[i];
    }
    GPIOB->clr = NOR_CS;
    int sent = spi_byte(0x9f);
    int maker = spi_byte(0xff);
    int type = spi_byte(0xff);
    int capacity = spi_byte(0xff);
    GPIOB->scr = NOR_CS;
    info->jedec_id = (uint8_t)maker << 16 | (uint8_t)type << 8 | (uint8_t)capacity;
    if (sent >= 0 && maker > 0 && maker < 255 && type > 0 && type < 255 && capacity >= 0x14 && capacity <= 0x1a) {
        nor_size = 1u << capacity;
    }
    info->nor_size = nor_size;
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
        uint32_t start = clock_ms();
        while (!(USART6->sts & USART_TDBE_FLAG)) {
            if (clock_ms() - start >= 100u) {
                return -1;
            }
        }
        USART6->dt = *bytes++;
    }
    return 0;
}

void led_progress(void)
{
    last_read = clock_ms();
    if (!flashing) {
        GPIOA->clr = GREEN_LED;
        GPIOA->omode &= ~GREEN_LED;
        GPIOA->cfgr = (GPIOA->cfgr & ~(3u << 28)) | (1u << 28);
        flashing = 1;
    }
}

int board_read(uint8_t region, uint32_t offset, uint8_t *data, size_t size)
{
    static const uint32_t base[REGION_COUNT] = {
        [MAIN_FLASH] = 0x08000000, [BOOT_ROM] = 0x1fffa400, [USER_DATA] = 0x1ffff800
    };
    if (region != SPI_NOR) {
        uint32_t address = base[region] + offset;
        while (size--) {
            int value = load_byte(address++);
            if (value < 0) {
                return -1;
            }
            *data++ = (uint8_t)value;
        }
        return 0;
    }
    int large = nor_size > (1u << 24);
    GPIOB->clr = NOR_CS;
    int value = spi_byte(large ? 0x13 : 0x03);
    for (int shift = large ? 24 : 16; shift >= 0 && value >= 0; shift -= 8) {
        value = spi_byte((uint8_t)(offset >> shift));
    }
    while (size-- && value >= 0) {
        value = spi_byte(0xff);
        *data++ = (uint8_t)value;
    }
    GPIOB->scr = NOR_CS;
    return value < 0 ? -1 : 0;
}

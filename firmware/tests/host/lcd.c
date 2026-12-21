#include "board.h"
#include "lcd.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned page, column, data_bytes;
static unsigned page_writes;
static unsigned font_reads;
static uint8_t panel[8][128];
static uint8_t startup[14];
static size_t startup_count;

void board_lcd_reset(bool asserted) { (void)asserted; }
void board_delay_us(uint32_t us) { (void)us; }

void board_lcd_write(bool data, const uint8_t *bytes, size_t size)
{
    if (!data && startup_count < sizeof startup) {
        assert(size <= sizeof startup - startup_count);
        memcpy(startup + startup_count, bytes, size);
        startup_count += size;
    } else if (data) {
        assert(page < 8 && size && column + size <= 128);
        data_bytes += size;
        memcpy(panel[page] + column, bytes, size);
        ++page_writes;
    } else if (size == 3 && bytes[0] >= 0xb0 && bytes[0] <= 0xb7) {
        page = 0xb7 - bytes[0];
        assert((bytes[1] & 0xf0) == 0x10 && bytes[2] < 16);
        column = ((bytes[1] & 15u) << 4) | bytes[2];
    }
}

static bool read_font(uint32_t address, uint8_t *out, size_t size)
{
    static const uint8_t chinese[28] = {
        0, 0, 0xfc, 0x03, 4, 1, 4, 1, 4, 1, 4, 1, 0xff, 0x3f,
        4, 1, 4, 1, 4, 1, 4, 1, 0xfc, 3, 0, 0, 0, 0
    };
    ++font_reads;
    if (address == 0x20d60c && size == sizeof chinese) {
        memcpy(out, chinese, sizeof chinese);
        return true;
    }
    if (address == 0x19c276 && size == 14) {
        memset(out, 0, size);
        out[0] = 0x05;
        out[1] = 0x20;
        out[2] = 0x08;
        out[3] = 0x02;
        return true;
    }
    return false;
}

int main(void)
{
    static const uint8_t expected_startup[] = {
        0xe2, 0x2c, 0x2e, 0x2f, 0x25, 0x81, 0x12, 0xa2, 0xc8, 0xa0, 0x40, 0xb0, 0xa6, 0xaf
    };
    lcd_init(5);
    assert(page_writes == 8);
    assert(startup_count == sizeof expected_startup && memcmp(startup, expected_startup, sizeof startup) == 0);
    lcd_set_font_reader(read_font);
    lcd_begin();
    lcd_text(0, 0, "\xd6\xd0");
    lcd_present();
    assert(font_reads == 1 && page_writes == 10);
    /* Store bytes as sent on the MSB-first wire, not as logical font columns. */
    assert(panel[0][1] == 0x3f && panel[1][1] == 0xc0);
    assert(panel[0][6] == 0xff && panel[1][6] == 0xfc);
    lcd_present();
    assert(page_writes == 10);

    lcd_begin();
    lcd_text(0, 1, "\xd6\xd0");
    lcd_text(119, 0, "\xd6\xd0");
    lcd_present();
    assert(font_reads == 1 && panel[0][1] == 0x1f && panel[1][1] == 0xe0);
    assert(panel[0][127] == 0);

    lcd_begin();
    lcd_frequency(4, 14, "145.50000");
    lcd_highlight(48);
    lcd_present();
    assert(panel[6][0] == 0xff && panel[7][127] == 0xff);
    assert(panel[2][10] != 0 && panel[3][10] != 0);

    lcd_begin();
    lcd_centered_text(16, 32, "\xd6\xd0");
    lcd_present();
    assert(panel[3][58] == 0x3f && panel[4][58] == 0xc0);
    assert(panel[3][63] == 0xff && panel[4][63] == 0xfc);
    assert(panel[2][58] == 0 && panel[5][58] == 0);

    lcd_begin();
    lcd_centered_text(16, 32, "MMDVM S2");
    lcd_present();
    assert(panel[3][36] == 0xa0 && panel[4][36] == 0x04);
    assert(panel[3][43] == 0xa0 && panel[3][64] == 0xa0);
    assert(panel[3][37] == 0x10 && panel[4][37] == 0x40);
    assert(panel[2][36] == 0 && panel[5][36] == 0);

    lcd_begin();
    lcd_centered_text(16, 32, "M\xd6\xd0");
    lcd_present();
    assert(panel[3][53] == 0xa0 && panel[4][53] == 0x04);
    assert(panel[3][61] == 0x3f && panel[4][61] == 0xc0);

    lcd_begin();
    lcd_invert_rect(126, 62, 4, 4);
    lcd_present();
    assert(panel[7][125] == 0 && panel[7][126] == 0x03 && panel[7][127] == 0x03);
    data_bytes = 0;
    lcd_invert_rect(127, 63, 1, 1);
    lcd_present();
    assert(data_bytes == 1);
    lcd_invert_rect(0, 63, 1, 1);
    lcd_invert_rect(120, 63, 1, 1);
    lcd_present();
    assert(data_bytes == 3 && panel[7][0] == 1 && panel[7][120] == 1);
    assert(panel[7][126] == 0x03 && panel[7][127] == 0x02);

    lcd_begin();
    lcd_centered_text(16, 32, "\xd6\xd0\xd6\xd0\xd6\xd0\xd6\xd0\xd6\xd0\xd6\xd0\xd6\xd0\xd6\xd0");
    lcd_present();
    assert(panel[3][9] == 0x3f && panel[3][107] == 0x3f);
    assert(panel[4][9] == 0xc0 && panel[4][107] == 0xc0);
    assert(panel[2][9] == 0 && panel[5][107] == 0);
    assert(lcd_text_width("ABC") == 21u);
    assert(lcd_text_width("M\xd6\xd0") == 21u);
    lcd_begin();
    lcd_right_text(126, 0, "M");
    lcd_present();
    assert(panel[0][119] == 0xa0 && panel[1][119] == 0x04);
    puts("Stock LCD bit order, GBK clipping, width measurement and native ASCII/GBK channel titles OK");
}

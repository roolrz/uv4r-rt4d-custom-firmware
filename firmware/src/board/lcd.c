#include "lcd.h"
#include "board.h"

#include <string.h>

/* Command bytes observed on the DM-UV4R page-addressed display. */
#define LCD_RESET             0xe2u
#define LCD_POWER_BOOST       0x2cu
#define LCD_POWER_REGULATE    0x2eu
#define LCD_POWER_ALL         0x2fu
#define LCD_RESISTOR_RATIO_5  0x25u
#define LCD_CONTRAST          0x81u
#define LCD_BIAS              0xa2u
#define LCD_COM_REVERSE       0xc8u
#define LCD_SEG_NORMAL        0xa0u
#define LCD_START_LINE_ZERO   0x40u
#define LCD_PAGE_BASE         0xb0u
#define LCD_COLUMN_HIGH_ZERO  0x10u
#define LCD_COLUMN_LOW_ZERO   0x00u
#define LCD_NORMAL            0xa6u
#define LCD_ON                0xafu

#define FONT_ASCII_BASE       0x19c000u
#define FONT_GBK_BASE         0x19e000u
#define FONT_ASCII_BYTES      14u
#define FONT_GBK_BYTES        28u
#define GBK_LEAD_FIRST        0x81u
#define GBK_TRAIL_FIRST       0x40u
#define GBK_TRAIL_SKIP        0x7fu
#define GBK_LAST              0xfeu
#define GBK_TRAILS_PER_LEAD   190u

/* Each of the five rows occupies three bits. */
#define GLYPH(a,b,c,d,e) (((a) << 12) | ((b) << 9) | ((c) << 6) | ((d) << 3) | (e))
static const uint16_t digits[] = {
    GLYPH(7,5,5,5,7), GLYPH(2,6,2,2,7), GLYPH(7,1,7,4,7), GLYPH(7,1,7,1,7),
    GLYPH(5,5,7,1,1), GLYPH(7,4,7,1,7), GLYPH(7,4,7,5,7), GLYPH(7,1,2,2,2),
    GLYPH(7,5,7,5,7), GLYPH(7,5,7,1,7),
};
static const uint16_t letters[] = {
    GLYPH(2,5,7,5,5), GLYPH(6,5,6,5,6), GLYPH(7,4,4,4,7), GLYPH(6,5,5,5,6),
    GLYPH(7,4,6,4,7), GLYPH(7,4,6,4,4), GLYPH(7,4,5,5,7), GLYPH(5,5,7,5,5),
    GLYPH(7,2,2,2,7), GLYPH(1,1,1,5,7), GLYPH(5,5,6,5,5), GLYPH(4,4,4,4,7),
    GLYPH(5,7,7,5,5), GLYPH(5,7,7,7,5), GLYPH(7,5,5,5,7), GLYPH(7,5,7,4,4),
    GLYPH(7,5,5,7,1), GLYPH(6,5,6,5,5), GLYPH(7,4,7,1,7), GLYPH(7,2,2,2,2),
    GLYPH(5,5,5,5,7), GLYPH(5,5,5,5,2), GLYPH(5,5,7,7,5), GLYPH(5,5,2,5,5),
    GLYPH(5,5,2,2,2), GLYPH(7,1,2,4,7),
};

static uint16_t glyph(char letter)
{
    if (letter >= '0' && letter <= '9') {
        return digits[letter - '0'];
    }
    if (letter >= 'a' && letter <= 'z') {
        letter -= 'a' - 'A';
    }
    if (letter >= 'A' && letter <= 'Z') {
        return letters[letter - 'A'];
    }
    switch (letter) {
    case '.': return GLYPH(0,0,0,0,2);
    case ':': return GLYPH(0,2,0,2,0);
    case '-': return GLYPH(0,0,7,0,0);
    case '/': return GLYPH(1,1,2,4,4);
    case '?': return GLYPH(7,1,3,0,2);
    case '*': return GLYPH(0,5,2,5,0);
    case '#': return GLYPH(5,7,5,7,5);
    case '>': return GLYPH(4,2,1,2,4);
    default:  return 0;
    }
}

enum { WIDTH = 128, HEIGHT = 64, PAGE_HEIGHT = 8, PAGES = HEIGHT / PAGE_HEIGHT, TEXT_HEIGHT = 2 * PAGE_HEIGHT };

static uint8_t pixel_wire_byte(uint8_t bits)
{
    /* Stock 0x08014A64 sends the low pixel bit first over the MSB-first bus. */
    bits = (uint8_t)((bits >> 4) | (bits << 4));
    bits = (uint8_t)(((bits & 0xccu) >> 2) | ((bits & 0x33u) << 2));
    return (uint8_t)(((bits & 0xaau) >> 1) | ((bits & 0x55u) << 1));
}

static void write_span(unsigned page, unsigned start, const uint8_t *pixels, unsigned count)
{
    /* The original positioning function uses page 0xB7 as the top line. */
    uint8_t position[] = {(uint8_t)(LCD_PAGE_BASE + PAGES - 1u - page),
                          LCD_COLUMN_HIGH_ZERO | (start >> 4), LCD_COLUMN_LOW_ZERO | (start & 15u)};
    uint8_t wire[WIDTH];
    for (unsigned col = 0; col < count; ++col) {
        wire[col] = pixel_wire_byte(pixels[col]);
    }
    board_lcd_write(false, position, sizeof position);
    board_lcd_write(true, wire, count);
}

static uint8_t frame[PAGES][WIDTH];
static uint8_t displayed[PAGES][WIDTH];
static LcdFontRead read_font;

typedef struct {
    uint16_t code;
    uint8_t columns[FONT_GBK_BYTES];
} CachedGlyph;

static CachedGlyph glyph_cache[64];

void lcd_set_font_reader(LcdFontRead reader)
{
    read_font = reader;
    memset(glyph_cache, 0, sizeof glyph_cache);
}

static const uint8_t *stock_glyph(uint16_t code)
{
    CachedGlyph *cached = &glyph_cache[(code ^ code >> 5) % 64u];
    if (cached->code == code) {
        return cached->columns;
    }
    if (!read_font) {
        return NULL;
    }
    uint32_t address = FONT_ASCII_BASE + FONT_ASCII_BYTES * (code - 0x20u);
    size_t size = FONT_ASCII_BYTES;
    if (code > 0xffu) {
        unsigned lead = code >> 8;
        unsigned trail = code & 0xffu;
        unsigned index = GBK_TRAILS_PER_LEAD * (lead - GBK_LEAD_FIRST) +
                         trail - GBK_TRAIL_FIRST - (trail > GBK_TRAIL_SKIP);
        address = FONT_GBK_BASE + FONT_GBK_BYTES * index;
        size = FONT_GBK_BYTES;
    }
    cached->code = 0;
    if (!read_font(address, cached->columns, size)) {
        return NULL;
    }
    /* Erased NOR is not a drawable glyph. */
    bool present = false;
    for (size_t i = 0; i < size; ++i) {
        present |= cached->columns[i] != 0xff;
    }
    if (!present) {
        return NULL;
    }
    cached->code = code;
    return cached->columns;
}

static bool pixel_in_glyph(const uint8_t *columns, uint16_t fallback, unsigned col, unsigned row)
{
    if (columns) {
        return (columns[col * 2u + row / PAGE_HEIGHT] & (1u << (row % PAGE_HEIGHT))) != 0;
    }
    if (row < 2u || row >= 12u || col >= 6u) {
        return false;
    }
    return (fallback & (4u >> (col / 2u)) << (3u * (4u - (row - 2u) / 2u))) != 0;
}

static void set_pixel(unsigned x, unsigned y)
{
    frame[y / PAGE_HEIGHT][x] |= (uint8_t)(1u << (y % PAGE_HEIGHT));
}

void lcd_begin(void)
{
    memset(frame, 0, sizeof frame);
}

void lcd_rect(unsigned x, unsigned y, unsigned width, unsigned height)
{
    for (unsigned row = 0; row < height && y + row < HEIGHT; ++row) {
        for (unsigned col = 0; col < width && x + col < WIDTH; ++col) {
            set_pixel(x + col, y + row);
        }
    }
}

void lcd_invert_rect(unsigned x, unsigned y, unsigned width, unsigned height)
{
    if (x >= WIDTH || y >= HEIGHT) {
        return;
    }
    unsigned right = width < WIDTH - x ? x + width : WIDTH;
    unsigned bottom = height < HEIGHT - y ? y + height : HEIGHT;
    for (unsigned row = y; row < bottom; ++row) {
        uint8_t mask = (uint8_t)(1u << (row % PAGE_HEIGHT));
        for (unsigned col = x; col < right; ++col) {
            frame[row / PAGE_HEIGHT][col] ^= mask;
        }
    }
}

void lcd_highlight(unsigned y)
{
    lcd_invert_rect(0, y, WIDTH, TEXT_HEIGHT);
}

static unsigned next_glyph(const uint8_t **text, uint16_t *code)
{
    const uint8_t *bytes = *text;
    uint16_t letter = *bytes++;
    unsigned width = 7;
    if (letter >= GBK_LEAD_FIRST && letter <= GBK_LAST &&
        *bytes >= GBK_TRAIL_FIRST && *bytes <= GBK_LAST && *bytes != GBK_TRAIL_SKIP) {
        letter = (uint16_t)((letter << 8) | *bytes++);
        width = 14;
    } else if (letter < 0x20u || letter > 0x7eu) {
        letter = '?';
    }
    *code = letter;
    *text = bytes;
    return width;
}

void lcd_text(unsigned x, unsigned y, const char *text)
{
    const uint8_t *bytes = (const uint8_t *)text;
    while (*bytes && x < WIDTH) {
        uint16_t code;
        unsigned width = next_glyph(&bytes, &code);
        if (x + width > WIDTH) {
            break;
        }
        if (code != ' ') {
            const uint8_t *columns = stock_glyph(code);
            uint16_t fallback = glyph(code <= 0x7eu ? (char)code : '?');
            unsigned start = !columns && width == 14u ? 3u : 0u;
            for (unsigned col = start; col < width; ++col) {
                for (unsigned row = 0; row < TEXT_HEIGHT && y + row < HEIGHT; ++row) {
                    if (pixel_in_glyph(columns, fallback, col - start, row)) {
                        set_pixel(x + col, y + row);
                    }
                }
            }
        }
        x += width;
    }
}

unsigned lcd_text_width(const char *text)
{
    const uint8_t *bytes = (const uint8_t *)text;
    unsigned width = 0;
    while (*bytes) {
        uint16_t code;
        width += next_glyph(&bytes, &code);
    }
    return width;
}

void lcd_right_text(unsigned right_x, unsigned y, const char *text)
{
    unsigned width = lcd_text_width(text);
    lcd_text(width < right_x ? right_x - width : 0, y, text);
}

void lcd_centered_text(unsigned y, unsigned height, const char *text)
{
    if (height < TEXT_HEIGHT) {
        return;
    }
    unsigned width = lcd_text_width(text);
    unsigned x = width < WIDTH ? (WIDTH - width) / 2u : 0;
    lcd_text(x, y + (height - TEXT_HEIGHT) / 2u, text);
}

void lcd_frequency(unsigned x, unsigned y, const char *digits)
{
    for (; *digits; ++digits) {
        unsigned scale = *digits == '.' ? 1u : 2u;
        unsigned width = 7u * scale;
        if (x + width > WIDTH) {
            break;
        }
        if (*digits >= ' ' && *digits <= '~' && *digits != ' ') {
            const uint8_t *columns = stock_glyph((uint8_t)*digits);
            uint16_t fallback = glyph(*digits);
            for (unsigned row = 0; row < 15u && y + row < HEIGHT; ++row) {
                unsigned source_y = 2u + row * 12u / 15u;
                for (unsigned col = 0; col < width; ++col) {
                    if (pixel_in_glyph(columns, fallback, col / scale, source_y)) {
                        set_pixel(x + col, y + row);
                    }
                }
            }
        }
        x += width;
    }
}

void lcd_present(void)
{
    for (unsigned page = 0; page < PAGES; ++page) {
        const uint8_t *src = frame[page];
        uint8_t *dst = displayed[page];
        unsigned col = 0;
        while (col < WIDTH) {
            while (col < WIDTH && src[col] == dst[col]) ++col;
            if (col == WIDTH) break;
            unsigned start = col, end = col + 1;
            /* A new address costs three command bytes. Merge shorter gaps. */
            while (++col < WIDTH && col - end <= 3u) {
                if (src[col] != dst[col]) end = col + 1;
            }
            write_span(page, start, src + start, end - start);
            memcpy(dst + start, src + start, end - start);
        }
    }
}

static uint8_t contrast_volume(uint8_t setting)
{
    /* The factory configuration stores electronic volume minus 13 at +0xE9. */
    return setting <= 50u ? (uint8_t)(13u + setting) : 0x15;
}

void lcd_set_contrast(uint8_t contrast_setting)
{
    const uint8_t command[] = {LCD_CONTRAST, contrast_volume(contrast_setting)};
    board_lcd_write(false, command, sizeof command);
}

void lcd_init(uint8_t contrast_setting)
{
    board_lcd_reset(true);
    board_delay_us(10000);
    board_lcd_reset(false);
    board_delay_us(10000);
    /* Controller startup commands from the original 0x08014910. */
    static const uint8_t power_up[] = {
        LCD_RESET, LCD_POWER_BOOST, LCD_POWER_REGULATE, LCD_POWER_ALL
    };
    for (size_t i = 0; i < sizeof power_up; ++i) {
        board_lcd_write(false, &power_up[i], 1);
        board_delay_us(i == 0 ? 1000 : 5000);
    }
    const uint8_t init[] = {
        LCD_RESISTOR_RATIO_5, LCD_CONTRAST, contrast_volume(contrast_setting), LCD_BIAS,
        LCD_COM_REVERSE, LCD_SEG_NORMAL, LCD_START_LINE_ZERO, LCD_PAGE_BASE, LCD_NORMAL, LCD_ON
    };
    board_lcd_write(false, init, sizeof init);
    lcd_begin();
    memset(displayed, 0xff, sizeof displayed);
    lcd_present();
}

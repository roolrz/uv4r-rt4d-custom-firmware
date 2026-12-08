#include "lcd.h"
#include "board.h"

#include <string.h>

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

static void write_page(unsigned page, const uint8_t pixels[WIDTH])
{
    /* The original positioning function uses page 0xB7 as the top line. */
    uint8_t position[] = {(uint8_t)(0xb7u - page), 0x10, 0x00};
    uint8_t wire[WIDTH];
    for (unsigned col = 0; col < WIDTH; ++col) {
        wire[col] = pixel_wire_byte(pixels[col]);
    }
    board_lcd_write(false, position, sizeof position);
    board_lcd_write(true, wire, sizeof wire);
}

static uint8_t frame[PAGES][WIDTH];
static uint8_t displayed[PAGES][WIDTH];
static LcdFontRead read_font;

typedef struct {
    uint16_t code;
    uint8_t columns[28];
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
    uint32_t address = 0x19c000u + 14u * (code - 0x20u);
    size_t size = 14;
    if (code > 0xffu) {
        unsigned lead = code >> 8;
        unsigned trail = code & 0xffu;
        unsigned index = 190u * (lead - 0x81u) + trail - 0x40u - (trail > 0x7fu);
        address = 0x19e000u + 28u * index;
        size = 28;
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
    if (letter >= 0x81u && letter <= 0xfeu && *bytes >= 0x40u && *bytes <= 0xfeu && *bytes != 0x7fu) {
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

void lcd_centered_text(unsigned y, unsigned height, const char *text)
{
    if (height < TEXT_HEIGHT) {
        return;
    }
    const uint8_t *bytes = (const uint8_t *)text;
    unsigned width = 0;
    while (*bytes && width <= WIDTH) {
        uint16_t code;
        width += next_glyph(&bytes, &code);
    }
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
            for (unsigned row = 0; row < 20 && y + row < HEIGHT; ++row) {
                unsigned source_y = 2u + row * 12u / 20u;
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
        if (memcmp(frame[page], displayed[page], WIDTH) != 0) {
            write_page(page, frame[page]);
            memcpy(displayed[page], frame[page], WIDTH);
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
    const uint8_t command[] = {0x81, contrast_volume(contrast_setting)};
    board_lcd_write(false, command, sizeof command);
}

void lcd_init(uint8_t contrast_setting)
{
    board_lcd_reset(true);
    board_delay_us(10000);
    board_lcd_reset(false);
    board_delay_us(10000);
    /* Controller startup commands from the original 0x08014910. */
    static const uint8_t power_up[] = {0xe2, 0x2c, 0x2e, 0x2f};
    for (size_t i = 0; i < sizeof power_up; ++i) {
        board_lcd_write(false, &power_up[i], 1);
        board_delay_us(i == 0 ? 1000 : 5000);
    }
    const uint8_t init[] = {0x25, 0x81, contrast_volume(contrast_setting), 0xa2,
                            0xc8, 0xa0, 0x40, 0xb0, 0xa6, 0xaf};
    board_lcd_write(false, init, sizeof init);
    lcd_begin();
    memset(displayed, 0xff, sizeof displayed);
    lcd_present();
}

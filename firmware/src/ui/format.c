#include "ui.h"

void line_char(Line *line, char c)
{
    if (line->length < sizeof line->text - 1u) {
        line->text[line->length++] = c;
        line->text[line->length] = '\0';
    }
}

void line_text(Line *line, const char *text)
{
    while (*text) {
        line_char(line, *text++);
    }
}

void line_number(Line *line, uint32_t number)
{
    char digits[10];
    unsigned count = 0;
    do {
        digits[count++] = (char)('0' + number % 10u);
        number /= 10u;
    } while (number);
    while (count) {
        line_char(line, digits[--count]);
    }
}

void line_hex(Line *line, uint8_t value)
{
    static const char digits[] = "0123456789ABCDEF";
    line_char(line, digits[value >> 4]);
    line_char(line, digits[value & 15u]);
}

void line_nac(Line *line, unsigned value)
{
    line_char(line, "0123456789ABCDEF"[(value >> 8) & 15u]);
    line_hex(line, (uint8_t)value);
}

void line_frequency(Line *line, uint32_t frequency)
{
    line_number(line, frequency / 100000u);
    line_char(line, '.');
    for (uint32_t place = 10000u; place; place /= 10u) {
        line_char(line, (char)('0' + frequency / place % 10u));
    }
}

void line_tone(Line *line, RadioTone tone)
{
    if (tone.kind == TONE_CTCSS && radio_tone_valid(tone)) {
        line_number(line, tone.value / 10u);
        line_char(line, '.');
        line_char(line, (char)('0' + tone.value % 10u));
    } else if ((tone.kind == TONE_DCS || tone.kind == TONE_DCS_REVERSE) && radio_tone_valid(tone)) {
        line_char(line, 'D');
        line_char(line, (char)('0' + ((tone.value >> 6) & 7u)));
        line_char(line, (char)('0' + ((tone.value >> 3) & 7u)));
        line_char(line, (char)('0' + (tone.value & 7u)));
        line_char(line, tone.kind == TONE_DCS ? 'N' : 'R');
    } else {
        line_char(line, '-');
    }
}

void line_step(Line *line, unsigned step)
{
    uint32_t value = fm_steps_10hz[step];
    line_number(line, value / 100u);
    if (value % 100u) {
        line_char(line, '.');
        line_char(line, (char)('0' + value / 10u % 10u));
        line_char(line, (char)('0' + value % 10u));
    }
    line_text(line, " KHZ");
}

void line_slot(Line *line, unsigned slot)
{
    for (unsigned place = 1000; place; place /= 10u) {
        line_char(line, (char)('0' + slot / place % 10u));
    }
}

/* The dot tracks the committed value independently of the focus highlight. */
unsigned choice_start(unsigned focus, unsigned count)
{
    if (count <= LIST_ROWS || !focus) return 0;
    return focus + 1u == count ? count - LIST_ROWS : focus - 1u;
}

void choice_row(unsigned row, const char *label, bool current, bool focused)
{
    unsigned y = (row + 1u) * 16u;
    static const uint8_t ring[] = {0x1c,0x22,0x41,0x41,0x41,0x22,0x1c};
    for (unsigned dy = 0; dy < 7; ++dy)
        for (unsigned dx = 0; dx < 7; ++dx)
            if (ring[dy] & (1u << dx)) lcd_rect(3 + dx, y + 4 + dy, 1, 1);
    if (current) lcd_rect(5, y + 6, 3, 3);
    lcd_text(14, y, label);
    if (focused) lcd_highlight(y);
}

/* Two rows of ASCII, with one cell reserved for the insertion caret. */
void input_box(const char *value)
{
    unsigned n = 0;
    while (value[n]) ++n;
    if (n > 31) { value += n - 31; n = 31; }
    char first[17] = {0};
    for (unsigned i = 0; i < n && i < 16; ++i) first[i] = value[i];
    lcd_rect(1, 16, 126, 1);
    lcd_rect(1, 47, 126, 1);
    lcd_rect(1, 17, 1, 30);
    lcd_rect(126, 17, 1, 30);
    lcd_text(6, n < 16 ? 24 : 16, first);
    if (n >= 16) lcd_text(6, 32, value + 16);
    lcd_rect(6 + 7 * (n % 16), n < 16 ? 26 : 34, 1, 12);
}

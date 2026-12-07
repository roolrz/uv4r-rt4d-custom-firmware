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

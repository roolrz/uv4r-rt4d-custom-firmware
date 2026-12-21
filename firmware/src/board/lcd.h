#ifndef RADIO_LCD_H
#define RADIO_LCD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef bool (*LcdFontRead)(uint32_t address, uint8_t *out, size_t size);

void lcd_init(uint8_t contrast_setting);
void lcd_set_contrast(uint8_t contrast_setting);
void lcd_set_font_reader(LcdFontRead reader);
void lcd_begin(void);
unsigned lcd_text_width(const char *gbk);
void lcd_text(unsigned x, unsigned y, const char *gbk);
void lcd_right_text(unsigned right_x, unsigned y, const char *gbk);
void lcd_centered_text(unsigned y, unsigned height, const char *gbk);
void lcd_frequency(unsigned x, unsigned y, const char *digits);
void lcd_rect(unsigned x, unsigned y, unsigned width, unsigned height);
void lcd_invert_rect(unsigned x, unsigned y, unsigned width, unsigned height);
void lcd_highlight(unsigned y);
void lcd_present(void);

#endif

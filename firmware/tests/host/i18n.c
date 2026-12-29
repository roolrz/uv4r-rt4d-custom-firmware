#include "i18n.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Host compiler encodes source strings in UTF-8; each ASCII byte is 7 px and
 * each non-ASCII UTF-8 codepoint corresponds to one 14 px GBK glyph on LCD. */
static unsigned utf8_lcd_width(const char *s)
{
    unsigned w = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        if (*p < 0x80u) {
            w += 7u;
            ++p;
        } else {
            w += 14u;
            ++p;
            while ((*p & 0xc0u) == 0x80u) {
                ++p;
            }
        }
    }
    return w;
}

int main(void)
{
    for (unsigned i = 0; i < UI_STR_COUNT; ++i) {
        UiStr id = (UiStr)i;
        const char *en = ui_str_for(UI_LANG_EN, id);
        const char *zh = ui_str_for(UI_LANG_ZH, id);
        assert(en && en[0] != '\0');
        assert(zh && zh[0] != '\0');
        size_t len = strlen(en);
        /* Every string must fit inside 128 px LCD with 2 px margin on both sides. */
        assert(len * 7u <= 124u);
        assert(utf8_lcd_width(zh) <= 124u);
        for (size_t j = 0; j < len; ++j) {
            unsigned char c = (unsigned char)en[j];
            assert(c >= 0x20u && c <= 0x7eu);
        }
    }

    assert(strcmp(ui_str_for(UI_LANG_ZH, STR_HF_SHORTCUT), "长按菜单升级基带") == 0);
    assert(strcmp(ui_str_for(UI_LANG_EN, STR_HF_SHORTCUT), "Hold MENU for BB") == 0);

    /* Key/value setting rows (left x=2, right x=126) must leave at least 5 px gap. */
    static const UiStr pairs[][2] = {
        {STR_LIGHT_TIME, STR_ALWAYS_ON},
        {STR_AUTO_LOCK, STR_OFF},
        {STR_LANGUAGE, STR_LANG_EN},
        {STR_LANGUAGE, STR_LANG_ZH},
        {STR_BANDWIDTH, STR_NARROW},
        {STR_BUSY_LOCK, STR_MATCHED_TONE},
        {STR_GLOBAL_PREFIX, STR_ULTRA_LOW},
        {STR_POWER, STR_ULTRA_LOW},
    };
    for (unsigned i = 0; i < sizeof pairs / sizeof pairs[0]; ++i) {
        for (unsigned lang = 0; lang < UI_LANG_COUNT; ++lang) {
            unsigned left = utf8_lcd_width(ui_str_for((UiLang)lang, pairs[i][0]));
            unsigned right = utf8_lcd_width(ui_str_for((UiLang)lang, pairs[i][1]));
            assert(left + 5u + right <= 124u);
        }
    }

    assert(strcmp(ui_str_for(UI_LANG_EN, UI_STR_COUNT), "") == 0);
    assert(strcmp(ui_str_for(UI_LANG_COUNT, STR_MENU), "Menu") == 0);

    ui_i18n_init(true, UI_LANG_PREF_AUTO);
    assert(ui_i18n_zh_available());
    assert(ui_i18n_pref() == UI_LANG_PREF_AUTO);
    assert(ui_i18n_lang() == UI_LANG_ZH);
    assert(strcmp(ui_lang_code(ui_i18n_lang()), "zh") == 0);
    assert(strcmp(ui_lang_pref_code(ui_i18n_pref()), "auto") == 0);
    assert(strcmp(TR(STR_MENU), ui_str_for(UI_LANG_ZH, STR_MENU)) == 0);
    assert(strcmp(TR(STR_MENU), "Menu") != 0);

    ui_i18n_set_pref(UI_LANG_PREF_EN);
    assert(ui_i18n_pref() == UI_LANG_PREF_EN);
    assert(ui_i18n_lang() == UI_LANG_EN);
    assert(strcmp(ui_lang_code(ui_i18n_lang()), "en") == 0);
    assert(strcmp(ui_lang_pref_code(ui_i18n_pref()), "en") == 0);
    assert(strcmp(TR(STR_MENU), "Menu") == 0);
    assert(strcmp(TR(STR_LANGUAGE), "Language") == 0);

    ui_i18n_set_pref(UI_LANG_PREF_ZH);
    assert(ui_i18n_pref() == UI_LANG_PREF_ZH);
    assert(ui_i18n_lang() == UI_LANG_ZH);
    assert(strcmp(ui_lang_pref_code(ui_i18n_pref()), "zh") == 0);

    ui_i18n_set_pref(UI_LANG_PREF_COUNT);
    assert(ui_i18n_pref() == UI_LANG_PREF_ZH);

    ui_i18n_init(false, UI_LANG_PREF_AUTO);
    assert(!ui_i18n_zh_available());
    assert(ui_i18n_pref() == UI_LANG_PREF_AUTO);
    assert(ui_i18n_lang() == UI_LANG_EN);
    assert(strcmp(TR(STR_MENU), "Menu") == 0);

    ui_i18n_set_pref(UI_LANG_PREF_ZH);
    assert(ui_i18n_pref() == UI_LANG_PREF_ZH);
    assert(ui_i18n_lang() == UI_LANG_EN);
    assert(strcmp(TR(STR_MENU), "Menu") == 0);

    ui_i18n_init(false, UI_LANG_PREF_COUNT);
    assert(ui_i18n_pref() == UI_LANG_PREF_AUTO);
    assert(ui_i18n_lang() == UI_LANG_EN);
    assert(strcmp(ui_str(UI_STR_COUNT), "") == 0);

    puts("i18n locale catalogs, 128px width bounds, ASCII validation and fallback rules OK");
    return 0;
}

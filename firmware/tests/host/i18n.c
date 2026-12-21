#include "i18n.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    for (unsigned i = 0; i < UI_STR_COUNT; ++i) {
        UiStr id = (UiStr)i;
        const char *en = ui_str_for(UI_LANG_EN, id);
        const char *zh = ui_str_for(UI_LANG_ZH, id);
        assert(en && en[0] != '\0');
        assert(zh && zh[0] != '\0');
        size_t len = strlen(en);
        assert(len <= 24u);
        for (size_t j = 0; j < len; ++j) {
            unsigned char c = (unsigned char)en[j];
            assert(c >= 0x20u && c <= 0x7eu);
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

    puts("i18n locale catalogs, ASCII validation and fallback rules OK");
    return 0;
}

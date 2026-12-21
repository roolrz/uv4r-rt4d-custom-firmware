#include "i18n.h"

static const char *const catalog_en[UI_STR_COUNT] = {
#include "locales/en.inc"
};

static const char *const catalog_zh[UI_STR_COUNT] = {
#include "locales/zh.inc"
};

static const char *const *const catalogs[UI_LANG_COUNT] = {
    [UI_LANG_EN] = catalog_en,
    [UI_LANG_ZH] = catalog_zh,
};

_Static_assert(sizeof catalog_en / sizeof catalog_en[0] == UI_STR_COUNT, "en catalog size");
_Static_assert(sizeof catalog_zh / sizeof catalog_zh[0] == UI_STR_COUNT, "zh catalog size");

static bool zh_available;
static UiLangPref language_pref = UI_LANG_PREF_AUTO;
static UiLang active_lang = UI_LANG_EN;

static void resolve_lang(void)
{
    if (language_pref == UI_LANG_PREF_EN || !zh_available) {
        active_lang = UI_LANG_EN;
    } else {
        active_lang = UI_LANG_ZH;
    }
}

void ui_i18n_init(bool zh_font_available, UiLangPref pref)
{
    zh_available = zh_font_available;
    language_pref = pref < UI_LANG_PREF_COUNT ? pref : UI_LANG_PREF_AUTO;
    resolve_lang();
}

void ui_i18n_set_pref(UiLangPref pref)
{
    if (pref >= UI_LANG_PREF_COUNT) {
        return;
    }
    language_pref = pref;
    resolve_lang();
}

UiLangPref ui_i18n_pref(void)
{
    return language_pref;
}

UiLang ui_i18n_lang(void)
{
    return active_lang;
}

bool ui_i18n_zh_available(void)
{
    return zh_available;
}

const char *ui_str_for(UiLang lang, UiStr id)
{
    if ((unsigned)id >= UI_STR_COUNT) {
        return "";
    }
    if ((unsigned)lang < UI_LANG_COUNT && catalogs[lang][id]) {
        return catalogs[lang][id];
    }
    return catalog_en[id] ? catalog_en[id] : "";
}

const char *ui_str(UiStr id)
{
    return ui_str_for(active_lang, id);
}

const char *ui_lang_code(UiLang lang)
{
    return lang == UI_LANG_ZH ? "zh" : "en";
}

const char *ui_lang_pref_code(UiLangPref pref)
{
    switch (pref) {
    case UI_LANG_PREF_ZH: return "zh";
    case UI_LANG_PREF_EN: return "en";
    default: return "auto";
    }
}

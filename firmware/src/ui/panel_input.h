#ifndef RADIO_PANEL_INPUT_H
#define RADIO_PANEL_INPUT_H

#include "app_tasks.h"

typedef struct {
    uint32_t held;
    uint32_t repeat_key;
    TickType_t repeat_at;
    TickType_t star_started, menu_started;
    bool ambiguous;
    bool star_pending;
    uint32_t shortcut;
} PanelKeys;

typedef struct {
    TickType_t at;
    uint32_t held;
    uint32_t pressed;
    uint32_t released;
    uint32_t ambiguous_event;
} PanelInput;

typedef struct {
    uint32_t pressed;
    bool toggle_lock;
    bool repeated, quick_menu, zones;
} PanelActions;

PanelInput panel_read(PanelKeys *keys, TickType_t now);
PanelActions panel_actions(PanelKeys *keys, const PanelInput *input, bool home, bool locked);

#endif

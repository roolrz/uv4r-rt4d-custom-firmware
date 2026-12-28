#include "panel_input.h"

PanelInput panel_read(PanelKeys *keys, TickType_t now)
{
    PanelInput input = {.at = now, .held = keys->held};
    InputEvent event;
    if (!input_read_event(&event)) {
        return input;
    }
    input.at = event.at;
    input.held = event.keys;
    input.ambiguous_event = event.ambiguous;
    if (event.resync) {
        keys->shortcut = 0;
        keys->star_pending = false;
        keys->repeat_key = 0;
    } else {
        input.pressed = event.keys & ~keys->held;
        input.released = keys->held & ~event.keys;
    }
    keys->held = event.keys;
    keys->ambiguous = event.ambiguous != 0;
    return input;
}

static void apply_star(PanelKeys *keys, const PanelInput *input, PanelActions *actions)
{
    bool ptt = (input->held & KEY_PTT) != 0;
    if (actions->pressed & KEY_STAR) {
        keys->star_started = input->at;
        keys->star_pending = !ptt;
        actions->pressed &= ~KEY_STAR;
    }
    if (!keys->star_pending) {
        return;
    }
    bool released = (input->released & KEY_STAR) != 0;
    bool held = (input->held & KEY_STAR) != 0;
    if (!ptt && (held || released) && input->at - keys->star_started >= pdMS_TO_TICKS(650)) {
        actions->toggle_lock = true;
        keys->star_pending = false;
    } else if (released) {
        if (!ptt) {
            actions->pressed |= KEY_STAR;
        }
        keys->star_pending = false;
    }
}

PanelActions panel_actions(PanelKeys *keys, const PanelInput *input, bool home, bool locked)
{
    PanelActions actions = {.pressed = input->pressed & ~KEY_PTT};
    if (home) {
        apply_star(keys, input, &actions);
        locked = locked != actions.toggle_lock;
        if (locked) {
            actions.pressed = 0;
        }
    } else {
        keys->star_pending = false;
    }

    /* Only defer the two single-key HOME gestures. Cancel on a chord or resync. */
    uint32_t shortcuts = KEY_MENU | KEY_HASH;
    if (!home || locked || keys->ambiguous) {
        keys->shortcut = 0;
    } else if ((input->held & ~shortcuts) || (input->held & shortcuts) == shortcuts) {
        keys->shortcut = 0;
        actions.pressed &= ~shortcuts;
    } else {
        if (actions.pressed & shortcuts) {
            keys->menu_started = input->at;
            keys->shortcut = actions.pressed & shortcuts;
            actions.pressed &= ~shortcuts;
        }
        if (keys->shortcut) {
            bool long_press = input->at - keys->menu_started >= pdMS_TO_TICKS(650);
            if (long_press || (input->released & keys->shortcut)) {
                actions.quick_menu = long_press && keys->shortcut == KEY_MENU;
                actions.zones = long_press && keys->shortcut == KEY_HASH;
                actions.pressed |= keys->shortcut;
                keys->shortcut = 0;
            }
        }
    }

    uint32_t held = keys->ambiguous || (home && locked) ? 0 : input->held & (KEY_UP | KEY_DOWN);
    if (held != keys->repeat_key) {
        keys->repeat_key = held;
        keys->repeat_at = input->at;
    } else if (held && !(held & (held - 1u)) && input->at - keys->repeat_at >= pdMS_TO_TICKS(350)) {
        actions.pressed |= held;
        keys->repeat_at = input->at - pdMS_TO_TICKS(250);
        actions.repeated = true;
    }
    return actions;
}

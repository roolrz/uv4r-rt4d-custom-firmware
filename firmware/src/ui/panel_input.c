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

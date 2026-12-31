#include "ui.h"
#include "panel_input.h"
#include "hf_bridge.h"
#include "task.h"

#include <string.h>

static StaticTask_t task_data;
static StackType_t stack[896];
static RadioRequest request;
static RadioView sides[2];
/* Single 4 KiB NOR sector scratch buffer shared by mutually exclusive UI task
 * writers (CPS, VFO save, SMS preset delete, and boot-time store loaders). */
static uint8_t ui_sector[NOR_SECTOR_SIZE];
/* Mutually exclusive screens. Each clears its state on entry. */
static union { DmrDirectory directory; Cps cps; HfTraceFrame trace_frame; } workspace;
static enum { WS_NONE, WS_CONTACTS, WS_CALL_LOG, WS_CPS } workspace_owner;

uint8_t *ui_sector_buffer(void)
{
    return ui_sector;
}

HfTraceFrame *ui_trace_frame(void)
{
    workspace_owner = WS_NONE;
    return &workspace.trace_frame;
}

void request_dmr_profile(const DmrProfile *profile)
{
    request.dmr = *profile;
    ++request.dmr_revision;
}

static void retry_dmr(void)
{
    ++request.dmr_revision;
}

static void task_ui(void *argument)
{
    (void)argument;
    const uint8_t *stock_settings = ui_stock_settings();
    const uint8_t *stock_state = ui_stock_state();
    power_load(ui_sector);
    packet_ui_load(ui_sector);
    RadioView *view = restore_selection(sides);
    if (radio_hf_memory(view->mode)) {
        request_dmr_profile(&view->memory_dmr);
    } else if (view->mode == RADIO_VFO_DMR) {
        sync_vfo_dmr(view);
    }
    SmsView sms = {0};
    Screen screen = HOME;
    Screen channels_return = HOME;
    Screen dmr_options_return = MENU;
    unsigned menu_cursor = 0;
    unsigned program_cursor = 0;
    Screen zones_return = MENU;
    StreamEditor stream_editor = {0};
    unsigned quick_field[RADIO_MEMORY_M17 + 1] = {FM_EDIT_SQL, DMR_EDIT_TARGET, FM_EDIT_SQL, DMR_EDIT_TARGET};
    Hf6853Call recent = {0};
    uint32_t recent_revision = 0;
    TickType_t recent_at = 0;
    bool reply_group = false;
    unsigned channel_cursor = 0;
    unsigned zone_cursor = 0;
    FmEditor fm_editor = {0};
    DmrEditor dmr_editor = {0};
    unsigned tool_cursor = 0;
    bool editing_user_power = false, editing_led = false, led_value = false;
    FmPower user_level = FM_POWER_LOW;
    bool info_counters = false;
    bool locked = false;
    PanelKeys panel_keys = {0};
    unsigned digits = 0;
    char entry[10] = {0};
    const char *notice = NULL;
    const char *last_rf = NULL;
    /* V3.16 state offsets for SK1/SK2 short press and stock action IDs. */
    const uint32_t monitor_keys = (stock_state[0x1f] == 1u ? KEY_SIDE1 : 0u) |
                                  (stock_state[0x21] == 1u ? KEY_SIDE2 : 0u);
    const uint32_t power_keys = (stock_state[0x1f] == 2u ? KEY_SIDE1 : 0u) |
                                (stock_state[0x21] == 2u ? KEY_SIDE2 : 0u);
    bool dirty = true;
    bool service_ready = false;
    Console console = {0};
    uint32_t console_losses = 0;
    bool cps_restart = false;
    bool was_receiving = false;
    TickType_t last_draw = 0;
    TickType_t wake = xTaskGetTickCount();
    TickType_t last_activity = wake;
    TickType_t last_log = wake - pdMS_TO_TICKS(1000);
    TickType_t last_signal = wake;
    TickType_t last_tune = wake;
    TickType_t last_key = wake;
    DisplaySettings display = {.values = {
        [DISPLAY_LANGUAGE] = (unsigned)ui_i18n_pref(),
        [DISPLAY_BRIGHTNESS] = stock_settings[STOCK_LIGHT_ENABLED] && stock_settings[STOCK_BRIGHTNESS] <= 4u
            ? stock_settings[STOCK_BRIGHTNESS] : 0u,
        [DISPLAY_LIGHT_TIME] = stock_settings[STOCK_LIGHT_TIME] <= 63u ? stock_settings[STOCK_LIGHT_TIME] : 3u,
        [DISPLAY_CONTRAST] = stock_settings[STOCK_CONTRAST] <= 50u ? stock_settings[STOCK_CONTRAST] : 8u,
        [DISPLAY_AUTOLOCK] = stock_settings[STOCK_AUTOLOCK] <= 63u ? stock_settings[STOCK_AUTOLOCK] : 0u
    }};
    uint8_t light_level = (uint8_t)display.values[DISPLAY_BRIGHTNESS];
    device_set_backlight(light_level);
    for (;;) {
        TickType_t now = xTaskGetTickCount();
        RadioStatus radio = radio_read_status();
        FmStatus fm = radio.fm;
        DmrStatus dmr = radio.dmr_revision == request.dmr_revision ? radio.dmr : (DmrStatus){0};
        DmrPhase radio_dmr_phase = radio.dmr.phase;
        bool receiving = fm.carrier || (dmr.phase == DMR_LISTENING && dmr.call.state == HF_CALL_RX_START);
        /* Freeze the displayed reply choices while the operator is choosing. */
        if (radio_is_vfo(view->mode)) view->digital_vfo = radio_is_dmr(view->mode);
        if (screen != REPLY) {
            if (recent_revision != request.dmr_revision || !radio_is_dmr(view->mode) ||
                now - recent_at >= pdMS_TO_TICKS(8000)) recent.source = 0;
            if (dmr.phase == DMR_LISTENING && dmr.call.state == HF_CALL_RX_START) {
                recent = dmr.call;
                recent_revision = request.dmr_revision;
                recent_at = now;
            }
        }
        if (receiving && !was_receiving) {
            last_activity = now;
        }
        was_receiving = receiving;

        /* Index a bounded batch each cycle so NOR reads yield to panel events. */
        dirty |= index_channels() && screen == CHANNELS;
        dirty |= index_zones() && screen == ZONES;

        if (screen == DMR_DIRECTORY && directory_scan(&workspace.directory)) {
            dirty = true;
        }

        PanelInput input = panel_read(&panel_keys, now);
        if (input.pressed) {
            last_activity = now;
        }
        TickType_t lock_timeout = pdMS_TO_TICKS(stock_timeout_ms((uint8_t)display.values[DISPLAY_AUTOLOCK]));
        if (receiving || screen != HOME || view->memory_scan || view->vfo.scan || input.held || digits) {
            last_key = now;
        } else if (!locked && lock_timeout && now - last_key >= lock_timeout) {
            locked = true;
            dirty = true;
        }
        if (screen == HOME && (input.pressed & KEY_PTT) && (view->vfo.scan || view->memory_scan || notice)) {
            view->vfo.scan = false;
            view->memory_scan = false;
            notice = NULL;
            dirty = true;
        }

        PanelActions actions = panel_actions(&panel_keys, &input, screen == HOME, locked);
        if (actions.toggle_lock) {
            locked = !locked;
            digits = 0;
            entry[0] = '\0';
            notice = NULL;
            dirty = true;
        }
        if (actions.repeated) {
            last_activity = now;
        }

        bool local_flash = false, request_flash = false;
        uint32_t pressed = actions.pressed;
        if (pressed) {
            dirty = true;
            notice = NULL;
            bool confirm = (pressed & KEY_MENU) != 0;
            bool move = (pressed & (KEY_UP | KEY_DOWN)) != 0;
            bool back = (pressed & KEY_BACK) != 0;
            if (screen == HOME && !(input.held & KEY_PTT) && !fm.transmitting &&
                radio_dmr_phase != DMR_TX_BIAS && radio_dmr_phase != DMR_KEYING && radio_dmr_phase != DMR_TX &&
                radio_dmr_phase != DMR_UNKEYING) {
                int digit = key_digit(pressed);
                bool vfo = radio_is_vfo(view->mode);
                ChannelList list = channel_list(view);
                if (digits && back) {
                    digits = 0;
                    entry[0] = '\0';
                } else if (digits && confirm) {
                    if (confirm_entry(view, entry, digits, &notice)) {
                        dmr = (DmrStatus){0};
                    }
                    digits = 0;
                    entry[0] = '\0';
                } else if (digit >= 0) {
                    view->vfo.scan = false;
                    view->memory_scan = false;
                    enter_digit(entry, &digits, (unsigned)digit, vfo);
                    if (digits == (vfo ? 8u : 4u)) {
                        if (confirm_entry(view, entry, digits, &notice)) {
                            dmr = (DmrStatus){0};
                        }
                        digits = 0;
                        entry[0] = '\0';
                    }
                } else if (digits) {
                    /* Ignore mode and tuning keys while an entry is in progress. */
                } else if (confirm && packet_popup_active()) {
                    packet_popup_open_detail(HOME);
                    screen = PACKETS;
                } else if (back && packet_popup_active()) {
                    packet_popup_dismiss();
                } else if (radio_is_stream(view->mode) && (actions.quick_menu || (pressed & KEY_FUNCTION))) {
                    stream_editor = (StreamEditor){.previous = HOME};
                    screen = STREAM_OPTIONS;
                } else if (actions.quick_menu) {
                    if (radio_is_dmr(view->mode)) {
                        dmr_editor = (DmrEditor){.quick = true, .cursor = quick_field[view->mode]};
                        dmr_options_return = HOME;
                        screen = DMR_OPTIONS;
                    } else {
                        bool data = view->mode==RADIO_MEMORY_FM && packet_active_mode()>=APRS_POSITION;
                        fm_editor = (FmEditor){.quick=true, .cursor=data ? FM_EDIT_POWER : quick_field[view->mode]};
                        screen = FM_OPTIONS;
                    }
                } else if (actions.zones) {
                    zones_return = HOME;
                    zone_cursor = 0;
                    for (unsigned i = 0; view->zone_active && i < indexed_zone_count(); ++i) {
                        if (indexed_zone_id(i) == view->zone_index) zone_cursor = i + 1;
                    }
                    screen = ZONES;
                } else if (confirm) {
                    screen = MENU;
                    menu_cursor = 0;
                } else if (pressed & KEY_HASH) {
                    view->memory_scan = false;
                    if (vfo) {
                        view->vfo.scan = false;
                        if (view->memory_valid) {
                            view->mode = memory_mode(view->channel.stock.mode);
                            sync_power(view);
                            if (radio_hf_memory(view->mode)) {
                                request_dmr_profile(&view->memory_dmr);
                                dmr = (DmrStatus){0};
                            }
                        } else if (list.count && select_channel(view, list.slots[0], false) == CHANNEL_READY) {
                            dmr = (DmrStatus){0};
                        } else {
                            channel_cursor = 0;
                            channels_return = HOME;
                            screen = CHANNELS;
                        }
                    } else {
                        view->mode = view->digital_vfo ? RADIO_VFO_DMR : RADIO_VFO;
                        if (view->digital_vfo) {
                            sync_vfo_dmr(view);
                            dmr = (DmrStatus){0};
                        }
                    }
                } else if (move) {
                    bool next = (pressed & KEY_UP) != 0;
                    if (vfo) {
                        view->vfo.scan = false;
                        view->vfo.frequency_10hz = fm_step_frequency(view->vfo.frequency_10hz, view->vfo.step, next);
                        view->vfo.tx_10hz = 0;
                        if (view->mode == RADIO_VFO_DMR) {
                            sync_vfo_dmr(view);
                            dmr = (DmrStatus){0};
                        }
                    } else if (!view->zone_active && channel_pending(view->slot)) {
                        notice = TR(STR_READING_CHANNELS_BUSY);
                    } else if (list.count > 1 || (list.count && list.slots[0] != view->slot)) {
                        view->memory_scan = false;
                        ChannelResult result = step_memory(view, next, false);
                        if (result == CHANNEL_READY) {
                            dmr = (DmrStatus){0};
                        } else {
                            notice = result == CHANNEL_READ_ERROR ? channel_error(result) :
                                     TR(STR_NO_OTHER_CHANNEL);
                        }
                    }
                } else if (back) {
                    if (view->vfo.scan || view->memory_scan) {
                        view->vfo.scan = false;
                        view->memory_scan = false;
                    } else {
                        view = &sides[view->side ^ 1u];
                        sync_power(view);
                        if (radio_hf_memory(view->mode)) {
                            request_dmr_profile(&view->memory_dmr);
                            dmr = (DmrStatus){0};
                        } else if (view->mode == RADIO_VFO_DMR) {
                            sync_vfo_dmr(view);
                            dmr = (DmrStatus){0};
                        }
                    }
                } else if (pressed & KEY_FUNCTION) {
                    if (radio_is_dmr(view->mode) && recent.source && !view->memory_scan) {
                        reply_group = recent.type == 2u;
                        screen = REPLY;
                    } else if (radio_is_dmr(view->mode)) {
                        const DmrProfile *prof = active_dmr_profile(view);
                        dmr_editor = (DmrEditor){.editing = true, .value = prof->contact_type != 1u};
                        dmr_options_return = HOME;
                        screen = DMR_OPTIONS;
                    } else {
                        packet_menu_open(screen);
                        screen = PACKETS;
                    }
                } else if (pressed & power_keys) {
                    view->memory_scan = false;
                    view->vfo.scan = false;
                    cycle_power(view);
                    if (radio_is_stream(view->mode)) {
                        notice = fm_power_label(dmr_power(view));
                        dmr = (DmrStatus){0};
                    } else if (radio_is_dmr(view->mode)) {
                        FmPower power = dmr_power(view);
                        dmr = (DmrStatus){0};
                        if (power == FM_POWER_ULTRA_LOW) {
                            notice = TR(STR_DMR_ULTRA_LOW_TEST);
                        } else {
                            notice = power == FM_POWER_HIGH ? TR(STR_DMR_HIGH_POWER) :
                                                            TR(STR_DMR_LOW_POWER);
                        }
                    } else {
                        notice = fm_power_label(fm_settings(view)->power);
                    }
                    if (follows_user(view)) {
                        notice = user_power() == FM_POWER_HIGH ? TR(STR_GLOBAL_HIGH) :
                                 user_power() == FM_POWER_LOW ? TR(STR_GLOBAL_LOW) :
                                                               TR(STR_GLOBAL_ULTRA_LOW);
                    }
                } else if (pressed & KEY_STAR) {
                    if (radio_is_hf(view->mode) && dmr.phase == DMR_ERROR && !dmr.stream_unavailable) {
                        retry_dmr();
                        dmr = (DmrStatus){0};
                    } else if (view->mode == RADIO_VFO) {
                        view->vfo.scan = !view->vfo.scan;
                    } else if (!vfo && list.count > 1) {
                        view->memory_scan = !view->memory_scan;
                        last_tune = now;
                    }
                    last_signal = now - pdMS_TO_TICKS(FM_SCAN_RESUME_MS);
                }
            } else if (screen == MENU) {
                unsigned count = menu_item_count(view->mode);
                if (menu_cursor >= count) {
                    menu_cursor = 0;
                }
                int digit = key_digit(pressed);
                if (digit >= 1 && digit <= (int)count) {
                    menu_cursor = (unsigned)(digit - 1);
                    confirm = true;
                }
                if (back) {
                    screen = HOME;
                } else if (move) {
                    menu_cursor = move_selection(menu_cursor, count, pressed);
                } else if (confirm) {
                    switch (menu_item_at(view->mode, menu_cursor)) {
                    case MENU_CONTACTS: {
                        if (workspace_owner != WS_CONTACTS) {
                            workspace.directory = (DmrDirectory){.calls = false};
                            workspace_owner = WS_CONTACTS;
                            directory_scan(&workspace.directory);
                        }
                        screen = DMR_DIRECTORY;
                        break;
                    }
                    case MENU_ZONES:
                        zones_return = MENU;
                        zone_cursor = 0;
                        screen = ZONES;
                        break;
                    case MENU_CHANNELS: {
                        ChannelList list = channel_list(view);
                        unsigned found = channel_index(list, view->slot);
                        channel_cursor = found < list.count ? found : 0;
                        channels_return = MENU;
                        screen = CHANNELS;
                        break;
                    }
                    case MENU_MESSAGES:
                        if (radio_is_dmr(view->mode)) {
                            if (!messages_pending()) {
                                sms = (SmsView){0};
                                load_sms_view(&sms);
                            }
                            screen = SMS;
                        } else {
                            packet_inbox_open(MENU);
                            screen = PACKETS;
                        }
                        break;
                    case MENU_CALL_LOG:
                        if (radio_is_dmr(view->mode)) {
                            unsigned saved = stock_le16(stock_state + 6);
                            unsigned head = saved < DMR_LOG_COUNT ? saved : 0;
                            if (workspace_owner != WS_CALL_LOG || workspace.directory.log_head != head) {
                                workspace.directory = (DmrDirectory){.calls = true, .log_head = head};
                                workspace_owner = WS_CALL_LOG;
                                directory_scan(&workspace.directory);
                            }
                            screen = DMR_DIRECTORY;
                        } else {
                            if (packet_active_mode() >= APRS_POSITION) {
                                packet_aprs_lists_open(MENU);
                            } else {
                                packet_log_open(MENU);
                            }
                            screen = PACKETS;
                        }
                        break;
                    case MENU_PROGRAM:
                        program_cursor = 0;
                        screen = PROGRAM;
                        break;
                    case MENU_SETTINGS:
                        tool_cursor = 0;
                        screen = TOOLS;
                        break;
                    default:
                        break;
                    }
                }
            } else if (screen == PROGRAM) {
                unsigned count = program_item_count(view->mode, packet_active_mode());
                if (program_cursor >= count) {
                    program_cursor = 0;
                }
                if (back) {
                    screen = MENU;
                } else if (move) {
                    program_cursor = move_selection(program_cursor, count, pressed);
                } else if (confirm) {
                    if (radio_is_stream(view->mode)) {
                        stream_editor = (StreamEditor){.previous = PROGRAM};
                        screen = program_cursor ? DETAILS : STREAM_OPTIONS;
                    } else if (view->mode == RADIO_MEMORY_DMR) {
                        if (program_cursor == 0) {
                            dmr_editor = (DmrEditor){0};
                            dmr_options_return = PROGRAM;
                            screen = DMR_OPTIONS;
                        } else {
                            screen = DETAILS;
                        }
                    } else if (view->mode == RADIO_VFO_DMR) {
                        if (program_cursor == 0u) {
                            view->mode = RADIO_VFO;
                            dmr = (DmrStatus){0};
                            screen = HOME;
                        } else if (program_cursor == 1u) {
                            dmr_editor = (DmrEditor){0};
                            dmr_options_return = PROGRAM;
                            screen = DMR_OPTIONS;
                        } else {
                            screen = DETAILS;
                        }
                    } else if (view->mode==RADIO_MEMORY_FM && packet_active_mode()>=APRS_POSITION) {
                        if (program_cursor==0) {
                            fm_editor = (FmEditor){.cursor=FM_EDIT_POWER};
                            screen = FM_OPTIONS;
                        } else if (program_cursor==1) {
                            packet_menu_open(PROGRAM);
                            screen = PACKETS;
                        } else screen = DETAILS;
                    } else {
                        unsigned idx = program_cursor;
                        if (view->mode == RADIO_VFO) {
                            if (idx == 0u) {
                                view->vfo.scan = false;
                                view->mode = RADIO_VFO_DMR;
                                sync_vfo_dmr(view);
                                dmr = (DmrStatus){0};
                                screen = HOME;
                                idx = 99u;
                            } else {
                                --idx;
                            }
                        }
                        if (idx == 0u) {
                            fm_editor = (FmEditor){.cursor = view->mode == RADIO_VFO ? 0u : 1u};
                            screen = FM_OPTIONS;
                        } else if (idx == 1u) {
                            packet_menu_open(PROGRAM);
                            screen = PACKETS;
                        } else if (idx == 2u) {
                            notice = view->mode != RADIO_VFO ? TR(STR_SELECT_VFO_FIRST) :
                                     view->vfo.power == FM_POWER_ULTRA_LOW ? TR(STR_ULTRA_LOW_NOT_SAVED) :
                                     save_working_vfo(view) ? TR(STR_VFO_SAVED) :
                                                              TR(STR_SAVE_FAILED_RETRY);
                        } else if (idx == 3u) {
                            if (fm_settings(view)->power == FM_POWER_ULTRA_LOW) {
                                notice = TR(STR_ULTRA_LOW_NOT_SAVED);
                            } else {
                                entry[0] = '\0';
                                digits = 0;
                                screen = STORE_CHANNEL;
                            }
                        } else if (idx == 4u) {
                            screen = DETAILS;
                        }
                    }
                }
            } else if (screen == PACKETS) {
                screen = packet_menu_key(view, pressed, &notice);
            } else if (screen == CHANNELS) {
                ChannelList list = channel_list(view);
                if (back) {
                    screen = channels_return;
                } else if (move && list.count) {
                    channel_cursor = move_selection(channel_cursor, list.count, pressed);
                } else if (confirm && channel_cursor < list.count) {
                    ChannelResult result = select_channel(view, list.slots[channel_cursor], false);
                    if (result == CHANNEL_READY) {
                        view->memory_scan = false;
                        screen = HOME;
                        dmr = (DmrStatus){0};
                    } else {
                        notice = channel_error(result);
                    }
                }
            } else if (screen == ZONES) {
                if (back) {
                    screen = zones_return;
                } else if (move) {
                    zone_cursor = move_selection(zone_cursor, indexed_zone_count() + 1u, pressed);
                } else if (confirm) {
                    if (zone_cursor == 0) {
                        view->zone_active = false;
                        view->memory_scan = false;
                        ChannelList list = channel_list(view);
                        unsigned found = channel_index(list, view->slot);
                        channel_cursor = found < list.count ? found : 0;
                        channels_return = ZONES;
                        screen = CHANNELS;
                    } else {
                        ChannelResult result = activate_zone(view, indexed_zone_id(zone_cursor - 1u));
                        if (result == CHANNEL_READY) {
                            screen = HOME;
                            dmr = (DmrStatus){0};
                        } else {
                            notice = result == CHANNEL_READ_ERROR ? TR(STR_ZONE_READ_FAILED) :
                                                                   TR(STR_ZONE_NO_USABLE_CHANNELS);
                        }
                    }
                }
            } else if (screen == STREAM_OPTIONS) {
                if (!handle_stream_editor(view, &stream_editor, pressed)) screen = stream_editor.previous;
            } else if (screen == REPLY) {
                if (back) {
                    screen = HOME;
                } else if (move && recent.type == 2u) {
                    reply_group = !reply_group;
                } else if (confirm) {
                    DmrEditor reply = {.editing = true, .count = 8, .value = reply_group};
                    dmr_id_text(reply.entry, reply_group ? recent.destination : recent.source);
                    for (unsigned i = 0; i < reply.count; ++i)
                        if (reply.entry[i] < '0' || reply.entry[i] > '9') reply.error = TR(STR_INVALID_TARGET_ID);
                    if (!reply.error) {
                        view->memory_scan = false;
                        handle_dmr_editor(&reply, view, KEY_MENU);
                    }
                    notice = reply.error;
                    recent.source = 0;
                    dmr = (DmrStatus){0};
                    screen = HOME;
                }
            } else if (screen == FM_OPTIONS) {
                bool editing = fm_editor.editing;
                if (!handle_fm_editor(&fm_editor, view, pressed) ||
                    (fm_editor.quick && editing && confirm && !fm_editor.editing)) {
                    screen = fm_editor.quick ? HOME : PROGRAM;
                }
                if (fm_editor.quick) quick_field[view->mode] = fm_editor.cursor;
            } else if (screen == DMR_OPTIONS) {
                bool editing = dmr_editor.editing;
                if (!handle_dmr_editor(&dmr_editor, view, pressed) ||
                    (dmr_options_return == HOME && !dmr_editor.editing &&
                     (!dmr_editor.quick || (editing && confirm)))) {
                    screen = dmr_options_return;
                }
                if (dmr_editor.quick) quick_field[view->mode] = dmr_editor.cursor;
            } else if (screen == DMR_DIRECTORY) {
                if (back) {
                    screen = MENU;
                } else if (move && workspace.directory.count) {
                    workspace.directory.cursor = move_selection(workspace.directory.cursor, workspace.directory.count, pressed);
                } else if (confirm && workspace.directory.count) {
                    if (!radio_is_dmr(view->mode)) {
                        notice = TR(STR_DMR_MODE_ONLY);
                    } else if (select_directory_target(&workspace.directory, view)) {
                        screen = HOME;
                        dmr = (DmrStatus){0};
                    } else {
                        notice = TR(STR_READ_FAILED);
                    }
                }
            } else if (screen == TOOLS) {
                if (editing_led) {
                    if (back) editing_led = false;
                    else if (move) led_value = !led_value;
                    else if (confirm) {
                        request.led_enabled = led_value;
                        editing_led = false;
                    }
                } else if (editing_user_power) {
                    if (back) editing_user_power = false;
                    else if (move) user_level = move_selection(user_level, FM_POWER_COUNT, pressed);
                    else if (confirm) {
                        notice = save_user_power(view, user_level);
                        editing_user_power = notice != NULL;
                        if (!notice) notice = TR(STR_POWER_SAVED);
                    }
                } else if (back) {
                    screen = MENU;
                } else if (move) {
                    tool_cursor = move_selection(tool_cursor, TOOL_COUNT, pressed);
                } else if (confirm) {
                    if (tool_cursor == TOOL_DISPLAY) {
                        display.cursor = 0;
                        display.editing = false;
                        display.values[DISPLAY_LANGUAGE] = (unsigned)ui_i18n_pref();
                        screen = DISPLAY_OPTIONS;
                    } else if (tool_cursor == TOOL_POWER) {
                        editing_user_power = true;
                        user_level = user_power();
                    } else if (tool_cursor == TOOL_LED) {
                        editing_led = true;
                        led_value = request.led_enabled;
                    } else if (tool_cursor == TOOL_DIAGNOSTICS) {
                        info_counters = false;
                        screen = INFO;
                    } else if (tool_cursor == TOOL_CONSOLE) {
                        screen = SERIAL_CONSOLE;
                    } else if (tool_cursor == TOOL_CPS) {
                        vfo_store_clear_pending();
                        workspace_owner = WS_CPS;
                        memset(&workspace.cps, 0, sizeof workspace.cps);
                        workspace.cps.sector = ui_sector;
                        cps_restart = false;
                        screen = CPS;
                    }
                }
            } else if (screen == STORE_CHANNEL) {
                int digit = key_digit(pressed);
                if (back) {
                    screen = PROGRAM;
                    entry[0] = '\0';
                    digits = 0;
                } else if (digit >= 0) {
                    if (digits == 4) {
                        digits = 0;
                    }
                    enter_digit(entry, &digits, (unsigned)digit, false);
                } else if (confirm && digits) {
                    unsigned number = (unsigned)parse_entry(entry, 10);
                    if (number == 0 || number > STOCK_CHANNEL_COUNT) {
                        notice = TR(STR_ENTER_1_1024);
                    } else if (save_new_fm_channel(number - 1u, fm_settings(view))) {
                        entry[0] = '\0';
                        digits = 0;
                        reset_channel_index();
                        screen = PROGRAM;
                        notice = TR(STR_CHANNEL_SAVED);
                    } else {
                        notice = TR(STR_SLOT_USED_ERROR);
                    }
                }
            } else if (screen == DISPLAY_OPTIONS) {
                bool was_editing = display.editing;
                if (!handle_display_options(&display, pressed)) {
                    screen = TOOLS;
                } else if (was_editing && !display.editing && confirm &&
                           display.cursor == DISPLAY_LANGUAGE) {
                    if (!remember_selection(view)) {
                        notice = TR(STR_RESUME_SAVE_FAILED);
                    }
                }
            } else if (screen == SMS) {
                if (!handle_sms_key(&sms, pressed)) {
                    screen = MENU;
                }
            } else if (screen == SERIAL_CONSOLE && service_ready && !console.hf_live &&
                       input.pressed == KEY_MENU && input.held == KEY_MENU && !panel_keys.ambiguous) {
                local_flash = true;
            } else if (screen == INFO && move) {
                info_counters = !info_counters;
            } else if (back) {
                if (service_ready) {
                    set_service_uart(false);
                    service_ready = false;
                    last_log = now - pdMS_TO_TICKS(1000);
                }
                if (screen == CPS && workspace.cps.sectors_written) {
                    cps_restart = true;
                } else {
                    screen = screen == DETAILS ? PROGRAM : TOOLS;
                }
            }
        }

        if ((screen == SERIAL_CONSOLE && !service_ready) || screen == CPS) {
            request.hf_live = false;
            request.fm_enabled = false;
            request.aprs_enabled = false;
            request.dmr_enabled = false;
            request.ptt_enabled = false;
            uint32_t arrivals = radio_set_request(&request);
            if (screen == CPS) {
                if (arrivals >= 2) ++workspace.cps.copy_overlaps;
                if (arrivals > workspace.cps.copy_peak) workspace.cps.copy_peak = arrivals;
            }
        }
        if (screen == SERIAL_CONSOLE) {
            if (!service_ready && !fm.active && radio_dmr_phase == DMR_IDLE) {
                console = (Console){0};
                set_service_uart(true);
                console_losses = 0;
                service_ready = true;
                dirty = true;
                console_write("DM-UV4R CONSOLE 1\r\n> ");
            }
            uint8_t byte;
            for (unsigned i = 0; !local_flash && service_ready && i < 96 && console_input_ready(&console, &console_losses) &&
                                 board_service_uart_read(&byte); ++i) {
                ConsoleEvent event = console_receive(&console, byte);
                if (event == CONSOLE_BAD_LINE) {
                    console_write("ERR invalid or overlong input\r\n> ");
                } else if (event == CONSOLE_CANCEL) {
                    console_write("\r\n> ");
                } else if (event == CONSOLE_LINE) {
                    if (!console_input_ready(&console, &console_losses)) {
                        break;
                    }
                    ConsoleResult result = console_command(&console, view, &fm, &dmr);
                    dirty = true;
                    if (result == CONSOLE_FLASH_REQUEST) {
                        request_flash = true;
                    } else if (result == CONSOLE_EXIT) {
                        set_service_uart(false);
                        service_ready = false;
                        screen = TOOLS;
                        last_log = now - pdMS_TO_TICKS(1000);
                        dirty = true;
                    } else {
                        if (result == CONSOLE_CHANNEL_STORED) {
                            reset_channel_index();
                        }
                        console_write("> ");
                    }
                    /* At most one completed command per UI cycle. */
                    break;
                }
            }
            if (local_flash || request_flash) {
                device_set_backlight((uint8_t)display.values[DISPLAY_BRIGHTNESS]);
                hf_bridge_flash(local_flash, !input.held && !panel_keys.ambiguous);
                device_set_backlight(light_level);
                panel_keys = (PanelKeys){0};
                console = (Console){0};
                console_losses = board_service_rx_dropped();
                now = last_activity = xTaskGetTickCount();
                dirty = true;
            }
        }
        if (screen == CPS && !cps_restart) {
            if (!service_ready && !fm.active && radio_dmr_phase == DMR_IDLE) {
                set_service_uart(true);
                service_ready = true;
                dirty = true;
            }
            uint8_t byte;
            BoardUartStats uart = board_service_uart_stats();
            workspace.cps.overrun = uart.overrun;
            workspace.cps.line_errors = uart.framing + uart.parity + uart.noise;
            workspace.cps.full = uart.full;
            workspace.cps.peak = uart.peak;
            const CpsIo cps_io = {read_stock, board_service_uart_write, write_cps_sector};
            for (unsigned i = 0; service_ready && i < 256 && board_service_uart_read(&byte); ++i) {
                bool connected = workspace.cps.connected;
                cps_receive(&workspace.cps, cps_io, byte, xTaskGetTickCount());
                if (connected && !workspace.cps.connected && workspace.cps.sectors_written) {
                    set_service_uart(false);
                    service_ready = false;
                    cps_restart = true;
                    dirty = true;
                }
            }
        }
        TickType_t light_timeout = pdMS_TO_TICKS(stock_timeout_ms((uint8_t)display.values[DISPLAY_LIGHT_TIME]));
        uint8_t requested_level = !light_timeout || now - last_activity < light_timeout ?
                                  (uint8_t)display.values[DISPLAY_BRIGHTNESS] : 0;
        if (screen == DISPLAY_OPTIONS && display.editing && display.cursor == DISPLAY_BRIGHTNESS) {
            requested_level = (uint8_t)display.value;
        }
        if (requested_level != light_level) {
            device_set_backlight(requested_level);
            light_level = requested_level;
        }
        bool monitoring = screen == HOME && !radio_is_hf(view->mode) &&
                          packet_active_mode()<APRS_POSITION && (input.held & monitor_keys);
        if (screen == HOME && view->mode == RADIO_VFO && view->vfo.scan && fm.active && fm.valid &&
            !fm.transmitting && fm.frequency_10hz == view->vfo.frequency_10hz) {
            if (fm.carrier) {
                last_signal = now;
            }
            if (!monitoring && fm_scan_advance(now, fm.tuned_at, last_signal, fm.carrier)) {
                view->vfo.frequency_10hz = fm_step_frequency(view->vfo.frequency_10hz, view->vfo.step, true);
                view->vfo.tx_10hz = 0;
                dirty = true;
            }
        }
        if (screen == HOME && view->memory_scan && !monitoring) {
            bool digital = radio_is_hf(view->mode);
            bool busy = digital ? dmr.busy : fm.carrier;
            if (busy) {
                last_signal = now;
            }
            bool ready = digital ? (dmr.phase == DMR_LISTENING && now - last_tune >= pdMS_TO_TICKS(350)) ||
                                   dmr.phase == DMR_ERROR || now - last_tune >= pdMS_TO_TICKS(4000) :
                         (fm.active && fm.valid && fm.frequency_10hz == view->memory_fm.frequency_10hz &&
                          now - fm.tuned_at >= pdMS_TO_TICKS(180) &&
                          now - last_tune >= pdMS_TO_TICKS(180)) || now - last_tune >= pdMS_TO_TICKS(4000);
            if (ready && !busy && now - last_signal >= pdMS_TO_TICKS(FM_SCAN_RESUME_MS)) {
                ChannelResult result = step_memory(view, true, true);
                if (result != CHANNEL_READY) {
                    view->memory_scan = false;
                    notice = result == CHANNEL_READ_ERROR ? channel_error(result) :
                             TR(STR_NO_SCAN_CHANNELS);
                }
                last_tune = now;
                dirty = true;
            }
        }
        FmSettings *settings = fm_settings(view);
        bool radio_enabled = screen != CPS && screen != SERIAL_CONSOLE;
        if (packet_ui_refresh(view, &request.packet)) {
            dirty = true;
        }
        if (fm.transmitting) {
            packet_popup_dismiss();
        }
        request.fm = *settings;
        request.aprs_enabled = radio_enabled && request.packet.mode >= APRS_POSITION;
        request.fm_enabled = radio_enabled && !radio_is_hf(view->mode) && !request.aprs_enabled;
        request.monitor = monitoring;
        request.hf_live = screen == SERIAL_CONSOLE && service_ready && console.hf_live &&
                          radio_is_hf(view->mode);
        request.dmr_enabled = request.hf_live || (radio_enabled && radio_is_hf(view->mode));
        request.ptt_enabled = screen == HOME && digits == 0 && !view->memory_scan && !view->vfo.scan;
        radio_set_request(&request);

        const char *rf = radio_is_hf(view->mode) ? dmr_state(&dmr) : fm_state(settings, &fm);
        TickType_t refresh = pdMS_TO_TICKS(screen == HOME ? 200 : 500);
        bool live_view = screen == PACKETS || screen == HOME || screen == CHANNELS || screen == INFO || screen == CPS;
        if (dirty || (screen == HOME && rf != last_rf) || (live_view && now - last_draw >= refresh)) {
            lcd_begin();
            switch (screen) {
            case HOME:
                draw_home(view, &(HomeViewState){&fm, &dmr, entry, notice, locked, monitoring,
                    recent.source && !view->memory_scan && recent_revision == request.dmr_revision});
                break;
            case STREAM_OPTIONS: draw_stream_options(view, &stream_editor); break;
            case REPLY: draw_reply(&recent, reply_group); break;
            case PACKETS: draw_packets(view, notice); break;
            case MENU: draw_menu(menu_cursor, view->mode, packet_active_mode()); break;
            case PROGRAM: draw_program(program_cursor, view->mode, packet_active_mode(), notice); break;
            case CHANNELS:
                draw_channels(view, channel_cursor, !view->zone_active && channels_indexing(), notice);
                break;
            case ZONES: draw_zones(zone_cursor, notice); break;
            case FM_OPTIONS:
                draw_fm_options(view, &fm_editor);
                break;
            case DMR_OPTIONS: draw_dmr_options(view, &dmr_editor); break;
            case DISPLAY_OPTIONS: draw_display_options(&display, notice); break;
            case DMR_DIRECTORY: draw_dmr_directory(&workspace.directory, notice); break;
            case STORE_CHANNEL: draw_store_channel(entry, notice); break;
            case SMS: draw_sms(&sms); break;
            case TOOLS:
                if (editing_led) {
                    draw_header_bar(TR(STR_LED), 1, 1);
                    choice_row(0, TR(STR_OFF), !request.led_enabled, !led_value);
                    choice_row(1, TR(STR_ON), request.led_enabled, led_value);
                } else if (editing_user_power) {
                    draw_power_options(TR(STR_GLOBAL_POWER), user_power(), user_level, notice);
                } else draw_tools(tool_cursor, request.led_enabled, notice);
                break;
            case INFO: draw_info(info_counters); break;
            case CPS: draw_cps(service_ready, cps_restart, &workspace.cps); break;
            case SERIAL_CONSOLE: draw_serial_console(service_ready, request.hf_live); break;
            case DETAILS: draw_details(view); break;
            }
            lcd_present();
            last_draw = now;
            dirty = false;
        }
        /* The volume switch may remove power without a shutdown interrupt.
         * Commit after presenting the new channel, outside TX and service modes. */
        if (screen == HOME && !digits && !board_ptt_pressed() && !fm.transmitting &&
            (radio_dmr_phase < DMR_TX_BIAS || radio_dmr_phase > DMR_UNKEYING) &&
            !remember_selection(view)) {
            notice = TR(STR_RESUME_SAVE_FAILED);
            dirty = true;
        }
        if (radio_enabled && (input.pressed || input.ambiguous_event || rf != last_rf || now - last_log >= pdMS_TO_TICKS(1000))) {
            write_radio_status(view, settings, &fm, rf, screen, input.pressed | input.ambiguous_event);
            last_rf = rf;
            last_log = now;
        }
        /* Wake immediately on a debounced key and drain queued transitions
         * without a fixed frame delay between each press and release. */
        TickType_t elapsed = xTaskGetTickCount() - now;
        if (elapsed < pdMS_TO_TICKS(20))
            input_wait(pdMS_TO_TICKS(20) - elapsed);
    }
}

void task_ui_start(RadioConfig *radio_config)
{
    static const char boot_status[] = "DM-UV4R BOOT LCD\r\n";
    board_status_write((const uint8_t *)boot_status, sizeof boot_status - 1u);
    const uint8_t *stock_settings = ui_stock_settings();
    lcd_init(stock_settings[STOCK_CONTRAST]);
    lcd_begin();
    lcd_text(4, 4, "DM-UV4R");
    lcd_text(4, 28, "STARTING");
    lcd_present();
    *radio_config = configure_stock();
    lcd_set_contrast(stock_settings[STOCK_CONTRAST]);
    uint8_t font_sample[28];
    bool zh_font = read_stock(0x20d60c, font_sample, sizeof font_sample) &&
                   font_sample[2] == 0xfcu && font_sample[3] == 0x03u;
    ui_i18n_init(zh_font, UI_LANG_PREF_AUTO);
    if (ui_flash_id()) {
        lcd_set_font_reader(read_stock);
    }
    request.led_enabled = true;
    configASSERT(xTaskCreateStatic(task_ui, "task_ui", sizeof stack / sizeof stack[0],
                                   NULL, UI_PRIORITY, stack, &task_data));
}

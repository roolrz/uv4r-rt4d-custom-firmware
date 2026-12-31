#include "ui.h"
#include "task.h"
#include "packet_store.h"
#include <string.h>

/* Manual overrides last until the next channel change or scan. */
static MdcMap mdc_channels;
static PacketModes channels;
static bool selected, modes_ok, path_ok, selected_rx_only;
static const char *blocked;
static PacketConfig config;

enum { APRS_STATION_MAX = 6, APRS_MESSAGE_MAX = 3 };

typedef struct {
    uint8_t kind;
    char from[10];
    char text[APRS_TEXT + 1];
} AprsStation;

typedef struct {
    char from[10];
    char to[10];
    char text[APRS_TEXT + 1];
} AprsMessage;

static AprsStation stations[APRS_STATION_MAX];
static AprsMessage messages[APRS_MESSAGE_MAX];
static uint8_t station_count, message_count;
static uint32_t last_serial;
static uint16_t mdc_last_id;
static bool mdc_seen;
static TickType_t received_at;
static bool fresh;
static bool popup_active, popup_is_msg;

void packet_ui_load(uint8_t *bytes)
{
    modes_ok = read_stock(MODES_ADDRESS,bytes,MODES_SIZE) && packet_modes_decode(&channels,bytes);
    selected = false;
    config = (PacketConfig){0};
    mdc_channels = (MdcMap){0};
    if (read_stock(MDC_STORE_ADDRESS, bytes, MDC_STORE_SIZE))
        mdc_map_decode(&mdc_channels, bytes);
    if (read_stock(PACKET_STORE_ADDRESS, bytes, PACKET_STORE_SIZE)) {
        packet_store_decode(&config, bytes);
    }
    path_ok = read_stock(PATH_ADDRESS,bytes,PATH_SIZE) && packet_path_decode(&config,bytes);
}

static unsigned cursor, page;
static RadioMode selected_mode;
static uint32_t selected_rx, selected_tx;
static unsigned selected_side, selected_slot;
static const char *const names[] = {"OFF","MDC1200","APRS POS","APRS MSG","APRS RX"};

enum {
    LAST_RX = APRS_LISTEN+1, EDIT_ID, EDIT_CALL, EDIT_POS, EDIT_TARGET, EDIT_TEXT, ITEMS
};

typedef enum {
    PKT_VIEW_MENU, PKT_VIEW_MODE, PKT_VIEW_SCOPE,
    PKT_VIEW_APRS_LISTS,
    PKT_VIEW_STATIONS,
    PKT_VIEW_MESSAGES,
    PKT_VIEW_DETAIL
} PacketView;

typedef enum {
    DETAIL_MDC,
    DETAIL_STATION,
    DETAIL_MESSAGE
} DetailKind;

static PacketView view_mode, detail_return;
static DetailKind detail_kind;
static uint8_t list_cursor, aprs_list_cursor, detail_index;
static bool list_return_to_aprs, records_from_settings;

static struct {
    char value[APRS_TEXT+1];
    bool active, alpha, south, west, replace;
    int last_key;
    TickType_t last_press;
} editor;

static bool set_id(const char *s);

static void begin_edit(void)
{
    memset(&editor,0,sizeof editor);
    editor.active=true;
    editor.alpha=cursor!=EDIT_ID && cursor!=EDIT_POS;
    editor.last_key=-1;
    if (cursor==EDIT_ID) {
        Line id={0};
        line_hex(&id,config.id>>8);
        line_hex(&id,config.id);
        strcpy(editor.value,id.text);
        editor.replace=true;
    }
    if (cursor==EDIT_CALL) strcpy(editor.value,config.call);
    if (cursor==EDIT_TARGET) strcpy(editor.value,config.target);
    if (cursor==EDIT_TEXT) strcpy(editor.value,config.text);
    if (cursor==EDIT_POS && config.position[0]) {
        memcpy(editor.value,config.position,4);
        memcpy(editor.value+4,config.position+5,2);
        memcpy(editor.value+6,config.position+9,5);
        memcpy(editor.value+11,config.position+15,2);
        editor.south=config.position[7]=='S';
        editor.west=config.position[17]=='W';
    }
}

/* Input positions as thirteen digits. Decimal points and symbol are fixed. */
static bool apply_edit(void)
{
    const char *v=editor.value;
    switch (cursor) {
    case EDIT_ID: return set_id(v);
    case EDIT_CALL: case EDIT_TARGET:
        if (!aprs_call(v)) return false;
        strcpy(cursor==EDIT_CALL ? config.call : config.target,v);
        return true;
    case EDIT_POS: {
        if (strlen(v)!=13) return false;
        char pos[]="0000.00N/00000.00E-";
        if (config.position[0]) {
            pos[8]=config.position[8];
            pos[18]=config.position[18];
        }
        memcpy(pos,v,4);
        memcpy(pos+5,v+4,2);
        memcpy(pos+9,v+6,5);
        memcpy(pos+15,v+11,2);
        if (editor.south) pos[7]='S';
        if (editor.west) pos[17]='W';
        if (!aprs_position(pos)) return false;
        strcpy(config.position,pos);
        return true;
    }
    case EDIT_TEXT:
        if (!aprs_message(v)) return false;
        strcpy(config.text,v);
        return true;
    default: return false;
    }
}

static void edit_key(uint32_t key, const char **notice)
{
    static const char *const letters[]={" -","-.,?!/","ABC","DEF","GHI","JKL","MNO","PQRS","TUV","WXYZ"};
    unsigned len=strlen(editor.value);
    unsigned limit=cursor==EDIT_ID ? 4 : cursor==EDIT_POS ? 13 : cursor==EDIT_TEXT ? APRS_TEXT : 9;
    int d=key_digit(key);
    TickType_t now=xTaskGetTickCount();
    if (key & KEY_BACK) editor.active=false;
    else if (key & KEY_MENU) {
        if (apply_edit()) {
            editor.active=false;
            /* Editing identity or text never selects a different PTT mode. */
            *notice=TR(STR_SAVED_IN_RAM);
        } else *notice=TR(STR_INVALID_FORMAT);
    } else if (key & KEY_STAR) {
        editor.replace=false;
        if (len) editor.value[len-1]=0;
    } else if (cursor==EDIT_POS && (key & KEY_UP)) editor.south=!editor.south;
    else if (cursor==EDIT_POS && (key & KEY_DOWN)) editor.west=!editor.west;
    else if (cursor!=EDIT_POS && (key & KEY_HASH)) editor.alpha=!editor.alpha;
    else if (d>=0) {
        if (cursor == EDIT_ID && editor.alpha && d != 2 && d != 3) return;
        if (editor.replace) {
            editor.value[0]=0;
            len=0;
            editor.replace=false;
        }
        const char *group=letters[d];
        if (editor.alpha && d==editor.last_key && len && now-editor.last_press<pdMS_TO_TICKS(700)) {
            const char *at=strchr(group,editor.value[len-1]);
            editor.value[len-1]=at && at[1] ? at[1] : group[0];
        } else if (len<limit) {
            editor.value[len]=editor.alpha ? group[0] : '0'+d;
            editor.value[len+1]=0;
        }
    }
    editor.last_key=d;
    editor.last_press=now;
}

static void draw_edit(const char *notice)
{
    const char *const titles[] = {
        TR(STR_MDC_NUMBER), TR(STR_MY_CALL), TR(STR_POSITION), TR(STR_TO_CALL), TR(STR_MESSAGE)
    };
    draw_header_bar(notice ? notice : titles[cursor-EDIT_ID], 1, 1);
    if (cursor == EDIT_POS) {
        Line pos={0};
        for (unsigned i=0; editor.value[i]; ++i) {
            if (i==4 || i==11) line_char(&pos,'.');
            if (i==6) while (pos.length < 16) line_char(&pos,' ');
            line_char(&pos,editor.value[i]);
        }
        input_box(pos.text);
        if (!notice) lcd_right_text(126,0,editor.south ? (editor.west ? "S W":"S E") :
                                                       (editor.west ? "N W":"N E"));
        lcd_text(2,48,TR(STR_POS_HINT));
    } else {
        if (!notice) lcd_right_text(126,0,editor.alpha ? "ABC":"123");
        input_box(editor.value);
        UiStr hint = cursor == EDIT_ID ? (editor.alpha ? STR_HEX_KEYS : STR_HEX_SWITCH) :
                     (editor.alpha ? STR_INPUT_DIGITS : STR_INPUT_LETTERS);
        lcd_text(2,48,TR(hint));
    }
}

static const char *requirements(const RadioView *view, PacketMode mode)
{
    if (mode!=APRS_POSITION && mode!=APRS_MESSAGE) return NULL;
    const FmSettings *fm=view->mode==RADIO_MEMORY_FM ? &view->memory_fm : &view->vfo;
    if (fm->receive_only) return TR(STR_RX_ONLY_CHANNEL);
    if (!path_ok) return TR(STR_CHECK_APRS_PATH);
    if (!config.call[0]) return TR(STR_SET_MY_CALL);
    if (mode==APRS_POSITION && !config.position[0]) return TR(STR_SET_POSITION_HINT);
    if (mode==APRS_MESSAGE && !config.target[0]) return TR(STR_SET_TO_CALL);
    if (mode==APRS_MESSAGE && !config.text[0]) return TR(STR_SET_MESSAGE);
    return NULL;
}

static const char *select_mode(RadioView *view, PacketMode mode)
{
    FmSettings *fm = fm_settings(view);
    if (mode != PACKET_OFF && (radio_is_hf(view->mode) || view->memory_scan || fm->scan))
        return TR(STR_SELECT_FM);
    const char *reason=requirements(view,mode);
    if (reason) return reason;
    blocked=NULL;
    selected = true;
    if (config.mode != mode) {
        fresh = false;
        popup_active = false;
    }
    config.mode = mode;
    selected_mode = view->mode;
    selected_rx_only = fm->receive_only;
    selected_rx = fm->frequency_10hz;
    selected_tx = fm->tx_10hz;
    selected_slot = view->slot;
    selected_side = view->side;
    return NULL;
}

static void record_aprs_packet(const PacketReport *r)
{
    /* Upsert station list (most recently heard first, dedup by callsign like Yaesu). */
    unsigned pos = station_count;
    for (unsigned i = 0; i < station_count; ++i) {
        if (!strcmp(stations[i].from, r->from)) {
            pos = i;
            break;
        }
    }
    if (pos == station_count) {
        if (station_count < APRS_STATION_MAX) {
            ++station_count;
        } else {
            pos = APRS_STATION_MAX - 1u;
        }
    }
    for (unsigned i = pos; i > 0; --i) {
        stations[i] = stations[i - 1u];
    }
    stations[0] = (AprsStation){.kind = (uint8_t)r->kind};
    strncpy(stations[0].from, r->from, sizeof stations[0].from - 1u);
    strncpy(stations[0].text, r->text, sizeof stations[0].text - 1u);

    if (r->kind == APRS_MESSAGE) {
        if (message_count < APRS_MESSAGE_MAX) {
            ++message_count;
        }
        for (unsigned i = message_count - 1u; i > 0; --i) {
            messages[i] = messages[i - 1u];
        }
        messages[0] = (AprsMessage){0};
        strncpy(messages[0].from, r->from, sizeof messages[0].from - 1u);
        strncpy(messages[0].to, r->to, sizeof messages[0].to - 1u);
        strncpy(messages[0].text, r->text, sizeof messages[0].text - 1u);
    }
}

bool packet_ui_refresh(RadioView *view, PacketConfig *next)
{
    FmSettings *fm = fm_settings(view);
    if (view->memory_scan || fm->scan) {
        selected = false;
        /* Keep a stored data channel silent during scanning. No TX draft
         * is loaded until the scan ends and PTT has been released. */
        bool aprs = view->memory_scan && view->mode==RADIO_MEMORY_FM &&
                    packet_mode(&channels,&mdc_channels,view->slot)>=APRS_POSITION;
        config.mode = aprs ? APRS_LISTEN : PACKET_OFF;
        fresh = popup_active = false;
        blocked = NULL;
    } else if (!selected || view->mode!=selected_mode || view->slot!=selected_slot ||
               fm->receive_only!=selected_rx_only || view->side!=selected_side || fm->frequency_10hz!=selected_rx || fm->tx_10hz!=selected_tx) {
        PacketMode mode = view->mode == RADIO_MEMORY_FM ?
            packet_mode(&channels,&mdc_channels,view->slot) : PACKET_OFF;
        const char *reason=select_mode(view,mode);
        if (reason) {
            select_mode(view,APRS_LISTEN);
            blocked=reason;
        }
        fresh = false;
        popup_active = false;
    }
    *next = config;
    PacketReport incoming;
    radio_read_packet(&incoming);
    bool arrived = false;
    if (incoming.serial != last_serial) {
        last_serial = incoming.serial;
        received_at = xTaskGetTickCount();
        fresh = config.mode != PACKET_OFF && (incoming.kind == MDC_ID) == (config.mode == MDC_ID);
        arrived = fresh;
        if (incoming.kind == MDC_ID) {
            mdc_last_id = incoming.id;
            mdc_seen = true;
        } else if (incoming.kind != PACKET_OFF) {
            record_aprs_packet(&incoming);
            popup_active = fresh;
            popup_is_msg = incoming.kind == APRS_MESSAGE;
        }
    }
    if (config.mode==PACKET_OFF || xTaskGetTickCount()-received_at>pdMS_TO_TICKS(10000)) {
        fresh = false;
        popup_active = false;
    }
    return arrived;
}

static const char *aprs_tag(uint8_t kind)
{
    return kind == APRS_MESSAGE ? "MSG" : kind == APRS_POSITION ? "POS" : "PKT";
}

bool packet_popup_active(void)
{
    if (!popup_active || config.mode < APRS_POSITION) return false;
    return popup_is_msg ? message_count > 0 : station_count > 0;
}

void packet_popup_dismiss(void)
{
    popup_active = false;
}

static Screen previous_screen;
typedef enum { PACKET_SECTION_ROOT, PACKET_SECTION_MDC, PACKET_SECTION_APRS } PacketSection;
static PacketSection active_section;
static unsigned section_cursor;

void packet_popup_open_detail(Screen from)
{
    active_section = PACKET_SECTION_ROOT;
    previous_screen = from;
    editor.active = false;
    popup_active = false;
    view_mode = PKT_VIEW_DETAIL;
    detail_return = PKT_VIEW_MENU;
    detail_kind = popup_is_msg ? DETAIL_MESSAGE : DETAIL_STATION;
    detail_index = 0;
    page = 1;
}

static void copy_clip(char dst[17], const char *src, unsigned max_chars)
{
    unsigned n = 0;
    while (n < max_chars && n < 16u && src[n]) {
        dst[n] = src[n];
        ++n;
    }
    dst[n] = '\0';
}

/* Format DDMM.mm[NS]?DDDMM.mm[EW] into 16-char "DDMM.mN DDDMM.mE" for pop-up. */
static bool compact_coord(const char *src, char out[17])
{
    if (strlen(src) < 18u || src[4] != '.' || src[14] != '.') return false;
    if (src[7] != 'N' && src[7] != 'S') return false;
    if (src[17] != 'E' && src[17] != 'W') return false;
    memcpy(out, src, 6u);
    out[6] = src[7];
    out[7] = ' ';
    memcpy(out + 8u, src + 9u, 7u);
    out[15] = src[17];
    out[16] = '\0';
    return true;
}

void draw_packet_popup(void)
{
    if (!packet_popup_active()) return;
    Line hdr = {0};
    char line1[17] = {0}, line2[17] = {0};
    if (popup_is_msg) {
        const AprsMessage *m = &messages[0];
        line_text(&hdr, "MSG ");
        line_text(&hdr, m->from);
        lcd_text(2, 16, hdr.text);
        if (config.call[0] && !strcmp(m->to, config.call)) {
            lcd_right_text(126, 16, "->ME");
        } else {
            lcd_right_text(126, 16, "APRS");
        }
        lcd_invert_rect(0, 16, 128, 15);
        copy_clip(line1, m->text, 16u);
        lcd_text(2, 32, line1);
        if (strlen(m->text) > 16u) {
            copy_clip(line2, m->text + 16u, 16u);
            lcd_text(2, 48, line2);
        } else {
            lcd_text(2, 48, TR(STR_POPUP_HINT));
        }
        return;
    }
    const AprsStation *s = &stations[0];
    line_text(&hdr, aprs_tag(s->kind));
    line_char(&hdr, ' ');
    line_text(&hdr, s->from);
    lcd_text(2, 16, hdr.text);
    lcd_right_text(126, 16, "APRS");
    lcd_invert_rect(0, 16, 128, 15);
    if (s->kind == APRS_POSITION && compact_coord(s->text, line1)) {
        lcd_text(2, 32, line1);
        const char *comment = strlen(s->text) > 19u ? s->text + 19u : "";
        while (*comment == ' ') ++comment;
        if (*comment) {
            copy_clip(line2, comment, 16u);
            lcd_text(2, 48, line2);
        } else {
            lcd_text(2, 48, TR(STR_POPUP_HINT));
        }
    } else {
        copy_clip(line1, s->text, 16u);
        lcd_text(2, 32, line1);
        if (strlen(s->text) > 16u) {
            copy_clip(line2, s->text + 16u, 16u);
            lcd_text(2, 48, line2);
        } else {
            lcd_text(2, 48, TR(STR_POPUP_HINT));
        }
    }
}

static bool mdc_send_id(void)
{
    return config.id != 0 && !selected_rx_only;
}

bool draw_packet_banner(unsigned y)
{
    if (config.mode==PACKET_OFF) return false;
    if (blocked && !fresh) {
        lcd_text(2,y,blocked);
        return true;
    }
    Line l={0};
    line_text(&l,names[config.mode]);
    if (config.mode==MDC_ID) {
        if (!mdc_send_id()) line_text(&l," RX");
        if (fresh && mdc_seen) {
            line_text(&l," <");
            line_hex(&l,mdc_last_id>>8);
            line_hex(&l,mdc_last_id);
        }
    } else if (fresh && station_count) {
        l = (Line){0};
        line_text(&l, aprs_tag(stations[0].kind));
        line_char(&l, ' ');
        line_text(&l, stations[0].from);
        line_text(&l, config.mode==APRS_POSITION ? " P" : config.mode==APRS_MESSAGE ? " M" : " R");
    }
    if (!fresh && config.mode==APRS_MESSAGE) {
        l=(Line){0};
        line_text(&l,"MSG >");
        line_text(&l,config.target);
    } else if (!fresh && config.mode==APRS_POSITION) {
        line_text(&l," PTT");
    }
    lcd_text(2,y,l.text);
    return true;
}

const char *channel_signal(unsigned slot)
{
    static const char *const tags[]={"FM","MDC","APRS","APRS","APRS"};
    return tags[packet_mode(&channels,&mdc_channels,slot)];
}

static unsigned mode_cursor, scope_cursor;
static PacketMode pending_mode;
static const uint8_t mdc_items[] = {PACKET_OFF, EDIT_ID, LAST_RX};
static const uint8_t aprs_items[] = {
    PACKET_OFF, EDIT_CALL, EDIT_POS, EDIT_TARGET, EDIT_TEXT, LAST_RX
};

static unsigned section_count(PacketSection section)
{
    return section == PACKET_SECTION_ROOT ? 3u :
           section == PACKET_SECTION_MDC ? (unsigned)(sizeof mdc_items / sizeof mdc_items[0]) :
                                           (unsigned)(sizeof aprs_items / sizeof aprs_items[0]);
}

static unsigned section_item(PacketSection section, unsigned index)
{
    if (section == PACKET_SECTION_MDC) {
        return mdc_items[index < sizeof mdc_items ? index : 0];
    }
    if (section == PACKET_SECTION_APRS) {
        return aprs_items[index < sizeof aprs_items ? index : 0];
    }
    return PACKET_OFF;
}

PacketMode packet_active_mode(void)
{
    return config.mode;
}

/* All APRS operations share one entry in the channel mode picker. */
static PacketSection signaling_type(PacketMode mode)
{
    return mode == PACKET_OFF ? PACKET_SECTION_ROOT :
           mode == MDC_ID ? PACKET_SECTION_MDC : PACKET_SECTION_APRS;
}

static const char *protocol_name(PacketSection type)
{
    return type == PACKET_SECTION_MDC ? "MDC1200" :
           type == PACKET_SECTION_APRS ? "APRS" : TR(STR_NONE);
}

const char *signaling_name(PacketMode mode)
{
    return protocol_name(signaling_type(mode));
}

void packet_menu_open(Screen from)
{
    previous_screen = from;
    editor.active = false;
    view_mode = PKT_VIEW_MENU;
    active_section = PACKET_SECTION_ROOT;
    section_cursor = signaling_type(config.mode);
    cursor = PACKET_OFF;
    page = 0;
}

void packet_aprs_lists_open(Screen from)
{
    records_from_settings = false;
    previous_screen = from;
    editor.active = false;
    view_mode = PKT_VIEW_APRS_LISTS;
    aprs_list_cursor = 0;
    list_return_to_aprs = true;
}

void packet_log_open(Screen from)
{
    active_section = PACKET_SECTION_ROOT;
    previous_screen = from;
    editor.active = false;
    view_mode = PKT_VIEW_DETAIL;
    detail_return = PKT_VIEW_MENU;
    detail_kind = DETAIL_MDC;
    detail_index = 0;
    page = 1;
}

void packet_inbox_open(Screen from)
{
    active_section = PACKET_SECTION_ROOT;
    previous_screen = from;
    editor.active = false;
    view_mode = PKT_VIEW_MESSAGES;
    list_cursor = 0;
    list_return_to_aprs = false;
}

static Screen save_channel_mode(RadioView *view, PacketMode mode, const char **notice)
{
    if (view->mode!=RADIO_MEMORY_FM || view->memory_scan)
        *notice=TR(STR_SELECT_FM_CHANNEL);
    else if (!modes_ok || (channels.next>=MODES_SIZE && packet_mode(&channels,&mdc_channels,view->slot)!=mode))
        *notice=TR(STR_CHECK_CPS_DATA);
    else if (requirements(view,mode)) *notice=requirements(view,mode);
    else {
        if (packet_mode(&channels,&mdc_channels,view->slot)!=mode) {
            uint8_t entry[4];
            packet_mode_record(entry,view->slot,mode);
            if (!append_packet_mode(channels.next,entry)) {
                *notice=TR(STR_SAVE_FAILED);
                return PACKETS;
            }
            packet_mode_set(&channels,view->slot,mode);
            channels.next+=4;
        }
        select_mode(view,mode);
        *notice=TR(STR_CHANNEL_MODE_SAVED);
        return HOME;
    }
    return PACKETS;
}

static const char *detail_text(void)
{
    if (detail_kind == DETAIL_STATION && detail_index < station_count) {
        return stations[detail_index].text;
    }
    if (detail_kind == DETAIL_MESSAGE && detail_index < message_count) {
        return messages[detail_index].text;
    }
    return "";
}

static const PacketMode aprs_modes[] = {APRS_LISTEN, APRS_POSITION, APRS_MESSAGE};
enum { APRS_MODE_COUNT = sizeof aprs_modes / sizeof aprs_modes[0] };

static const char *aprs_operation(PacketMode mode)
{
    switch (mode) {
    case APRS_LISTEN: return TR(STR_STATUS_RX_ONLY);
    case APRS_POSITION: return TR(STR_SEND_POS);
    case APRS_MESSAGE: return TR(STR_SEND_MSG);
    default: return TR(STR_INACTIVE);
    }
}

static Screen apply_signaling(RadioView *view, PacketMode mode, const char **notice)
{
    *notice = requirements(view, mode);
    if (*notice) return PACKETS;
    if (view->mode == RADIO_MEMORY_FM) {
        pending_mode = mode;
        scope_cursor = 0;
        view_mode = PKT_VIEW_SCOPE;
        return PACKETS;
    }
    *notice = select_mode(view, mode);
    return *notice ? PACKETS : HOME;
}

Screen packet_menu_key(RadioView *view, uint32_t key, const char **notice)
{
    if (editor.active) {
        edit_key(key, notice);
        return PACKETS;
    }
    if (view_mode == PKT_VIEW_APRS_LISTS) {
        if (key & KEY_BACK) {
            if (!records_from_settings) return previous_screen;
            view_mode = PKT_VIEW_MENU;
            return PACKETS;
        }
        if (key & (KEY_UP | KEY_DOWN)) aprs_list_cursor = move_selection(aprs_list_cursor, 2u, key);
        else if (key & KEY_MENU) {
            list_cursor = 0;
            list_return_to_aprs = true;
            view_mode = aprs_list_cursor == 0u ? PKT_VIEW_STATIONS : PKT_VIEW_MESSAGES;
        }
        return PACKETS;
    }
    if (view_mode == PKT_VIEW_STATIONS || view_mode == PKT_VIEW_MESSAGES) {
        unsigned count = view_mode == PKT_VIEW_STATIONS ? station_count : message_count;
        if (key & KEY_BACK) {
            if (list_return_to_aprs) {
                view_mode = PKT_VIEW_APRS_LISTS;
                return PACKETS;
            }
            return previous_screen;
        }
        if (count && (key & (KEY_UP | KEY_DOWN))) {
            list_cursor = (uint8_t)move_selection(list_cursor, count, key);
        } else if (count && (key & KEY_MENU)) {
            detail_return = view_mode;
            detail_kind = view_mode == PKT_VIEW_STATIONS ? DETAIL_STATION : DETAIL_MESSAGE;
            detail_index = list_cursor;
            page = 1;
            view_mode = PKT_VIEW_DETAIL;
        }
        return PACKETS;
    }
    if (view_mode == PKT_VIEW_DETAIL) {
        if (key & (KEY_BACK | KEY_MENU)) {
            if (detail_return == PKT_VIEW_STATIONS || detail_return == PKT_VIEW_MESSAGES) {
                view_mode = detail_return;
                return PACKETS;
            }
            if (detail_return == PKT_VIEW_MENU && active_section == PACKET_SECTION_MDC && cursor == LAST_RX) {
                view_mode = PKT_VIEW_MENU;
                return PACKETS;
            }
            return previous_screen;
        }
        if (key & (KEY_UP | KEY_DOWN)) {
            if (strlen(detail_text()) > 48u) {
                page = 3u - page;
            }
        }
        return PACKETS;
    }
    if (view_mode == PKT_VIEW_SCOPE) {
        if (key & KEY_BACK) {
            view_mode = active_section == PACKET_SECTION_APRS ? PKT_VIEW_MODE : PKT_VIEW_MENU;
        } else if (key & (KEY_UP | KEY_DOWN)) {
            scope_cursor = move_selection(scope_cursor, 2, key);
        } else if (key & KEY_MENU) {
            if (scope_cursor) return save_channel_mode(view, pending_mode, notice);
            *notice = select_mode(view, pending_mode);
            if (!*notice) return HOME;
        }
        return PACKETS;
    }
    if (view_mode == PKT_VIEW_MODE) {
        if (key & KEY_BACK) view_mode = PKT_VIEW_MENU;
        else if (key & (KEY_UP | KEY_DOWN)) mode_cursor = move_selection(mode_cursor, APRS_MODE_COUNT, key);
        else if (key & KEY_MENU) return apply_signaling(view, aprs_modes[mode_cursor], notice);
        return PACKETS;
    }
    if (active_section == PACKET_SECTION_ROOT) {
        if (key & KEY_BACK) return previous_screen;
        if (key & (KEY_UP | KEY_DOWN)) section_cursor = move_selection(section_cursor, 3, key);
        else if (key & KEY_MENU) {
            if (!section_cursor) return apply_signaling(view, PACKET_OFF, notice);
            active_section = (PacketSection)section_cursor;
            section_cursor = 0;
            cursor = PACKET_OFF;
        }
        return PACKETS;
    }
    unsigned item = section_item(active_section, section_cursor);
    cursor = item;
    if (key & KEY_BACK) {
        section_cursor = active_section;
        active_section = PACKET_SECTION_ROOT;
    } else if (key & (KEY_UP|KEY_DOWN)) {
        section_cursor=move_selection(section_cursor,section_count(active_section),key);
        cursor=section_item(active_section,section_cursor);
    } else if (key & KEY_MENU) {
        if (item == LAST_RX) {
            if (active_section == PACKET_SECTION_APRS) {
                packet_aprs_lists_open(previous_screen);
                records_from_settings = true;
            } else {
                detail_return = PKT_VIEW_MENU;
                detail_kind = DETAIL_MDC;
                page = 1;
                view_mode = PKT_VIEW_DETAIL;
            }
        } else if (item >= EDIT_ID) {
            begin_edit();
        } else if (active_section == PACKET_SECTION_MDC) {
            return apply_signaling(view, MDC_ID, notice);
        } else {
            mode_cursor = 0;
            for (unsigned i = 0; i < APRS_MODE_COUNT; ++i)
                if (aprs_modes[i] == config.mode) mode_cursor = i;
            view_mode = PKT_VIEW_MODE;
        }
    }
    return PACKETS;
}

static void draw_detail(void)
{
    Line l = {0};
    if (detail_kind == DETAIL_MDC) {
        draw_header_bar(TR(STR_LAST_RX), 1u, 1u);
        if (!mdc_seen) {
            lcd_text(2, 16, TR(STR_NO_PACKETS));
        } else {
            line_text(&l, "MDC ");
            line_hex(&l, mdc_last_id >> 8);
            line_hex(&l, mdc_last_id);
            draw_line(16, &l);
        }
        lcd_text(2, 48, TR(STR_BACK_TO_EXIT));
        return;
    }
    const char *text = detail_text();
    unsigned total = strlen(text);
    unsigned pages = total > 48u ? 2u : 1u;
    if (page > pages) page = 1u;
    if (detail_kind == DETAIL_STATION) {
        if (detail_index >= station_count) {
            draw_header_bar(TR(STR_STATION_LIST), 1u, 1u);
            lcd_text(2, 16, TR(STR_NO_PACKETS));
            lcd_text(2, 48, TR(STR_BACK_TO_EXIT));
            return;
        }
        const AprsStation *s = &stations[detail_index];
        line_text(&l, aprs_tag(s->kind));
        line_char(&l, ' ');
        line_text(&l, s->from);
        draw_header_bar(l.text, page, pages);
    } else {
        if (detail_index >= message_count) {
            draw_header_bar(TR(STR_MESSAGE_LIST), 1u, 1u);
            lcd_text(2, 16, TR(STR_NO_PACKETS));
            lcd_text(2, 48, TR(STR_BACK_TO_EXIT));
            return;
        }
        const AprsMessage *m = &messages[detail_index];
        line_text(&l, "MSG ");
        line_text(&l, m->from);
        draw_header_bar(l.text, page, pages);
        if (page == 1u && m->to[0] && total <= 32u) {
            l.length = 0; l.text[0] = '\0';
            line_text(&l, ">");
            line_text(&l, m->to);
            draw_line(16, &l);
            char row[17];
            copy_clip(row, text, 16u);
            lcd_text(2, 32, row);
            if (total > 16u) {
                copy_clip(row, text + 16u, 16u);
                lcd_text(2, 48, row);
            }
            return;
        }
    }
    unsigned start = (page - 1u) * 48u;
    for (unsigned r = 0; r < 3u; ++r) {
        unsigned off = start + r * 16u;
        if (off >= total) break;
        char row[17];
        copy_clip(row, text + off, 16u);
        lcd_text(2, 16u + r * 16u, row);
    }
}

void draw_packets(const RadioView *view, const char *notice)
{
    (void)view;
    Line l={0};
    if (editor.active) {
        draw_edit(notice);
        return;
    }
    if (view_mode == PKT_VIEW_APRS_LISTS) {
        draw_header_bar(TR(STR_CALL_LOG_APRS), 1u, 1u);
        const char *const labels[2] = {TR(STR_STATION_LIST), TR(STR_MESSAGE_LIST)};
        const uint8_t counts[2] = {station_count, message_count};
        for (unsigned i = 0; i < 2u; ++i) {
            unsigned y = 16u + i * 16u;
            lcd_text(4, y, labels[i]);
            l.length = 0; l.text[0] = '\0';
            line_number(&l, counts[i]);
            lcd_right_text(124, y, l.text);
            if (i == aprs_list_cursor) lcd_highlight(y);
        }
        lcd_text(2, 48, TR(STR_UP_DN_MENU_OK));
        return;
    }
    if (view_mode == PKT_VIEW_STATIONS) {
        unsigned pages = station_count ? (station_count + LIST_ROWS - 1u) / LIST_ROWS : 1u;
        draw_header_bar(TR(STR_STATION_LIST), list_cursor / LIST_ROWS + 1u, pages);
        if (!station_count) {
            lcd_text(2, 16, TR(STR_NO_PACKETS));
            lcd_text(2, 48, TR(STR_BACK_TO_EXIT));
            return;
        }
        unsigned start = (list_cursor / LIST_ROWS) * LIST_ROWS;
        for (unsigned i = 0; i < LIST_ROWS && start + i < station_count; ++i) {
            unsigned idx = start + i;
            unsigned y = 16u * (i + 1u);
            l.length = 0; l.text[0] = '\0';
            line_number(&l, idx + 1u);
            line_char(&l, ' ');
            line_text(&l, stations[idx].from);
            draw_line(y, &l);
            lcd_right_text(124, y, aprs_tag(stations[idx].kind));
            if (idx == list_cursor) lcd_highlight(y);
        }
        return;
    }
    if (view_mode == PKT_VIEW_MESSAGES) {
        unsigned pages = message_count ? (message_count + LIST_ROWS - 1u) / LIST_ROWS : 1u;
        draw_header_bar(TR(STR_MESSAGE_LIST), list_cursor / LIST_ROWS + 1u, pages);
        if (!message_count) {
            lcd_text(2, 16, TR(STR_NO_PACKETS));
            lcd_text(2, 48, TR(STR_BACK_TO_EXIT));
            return;
        }
        unsigned start = (list_cursor / LIST_ROWS) * LIST_ROWS;
        for (unsigned i = 0; i < LIST_ROWS && start + i < message_count; ++i) {
            unsigned idx = start + i;
            unsigned y = 16u * (i + 1u);
            l.length = 0; l.text[0] = '\0';
            line_number(&l, idx + 1u);
            line_char(&l, ' ');
            line_text(&l, messages[idx].from);
            line_char(&l, ' ');
            for (unsigned k = 0; k < 6u && messages[idx].text[k] && l.length < 16u; ++k) {
                line_char(&l, messages[idx].text[k]);
            }
            draw_line(y, &l);
            if (idx == list_cursor) lcd_highlight(y);
        }
        return;
    }
    if (view_mode == PKT_VIEW_DETAIL) {
        draw_detail();
        return;
    }
    if (view_mode == PKT_VIEW_SCOPE) {
        draw_header_bar(notice ? notice : TR(STR_DATA_SCOPE),1,1);
        const char *action = pending_mode == PACKET_OFF ? TR(STR_NO_SIGNAL) :
                             pending_mode == MDC_ID ? (mdc_send_id() ? "MDC1200 + ID" : "MDC1200 RX") :
                             pending_mode == APRS_POSITION ? TR(STR_APRS_POSITION) :
                             pending_mode == APRS_MESSAGE ? TR(STR_APRS_MESSAGE) : TR(STR_APRS_RX_ONLY);
        lcd_text(2,16,action);
        lcd_text(4,32,TR(STR_USE_NOW));
        lcd_text(4,48,TR(STR_USE_CHANNEL));
        lcd_highlight(32+16*scope_cursor);
        return;
    }
    if (view_mode == PKT_VIEW_MODE) {
        draw_header_bar(notice ? notice : TR(STR_DATA_MODE), 1, 1);
        for (unsigned i = 0; i < APRS_MODE_COUNT; ++i)
            choice_row(i, aprs_operation(aprs_modes[i]), config.mode == aprs_modes[i], mode_cursor == i);
        return;
    }
    if (active_section == PACKET_SECTION_ROOT) {
        draw_header_bar(notice ? notice : TR(STR_SIGNALING), 1, 1);
        for (unsigned i = 0; i < 3; ++i)
            choice_row(i, protocol_name(i), signaling_type(config.mode) == i, section_cursor == i);
        return;
    }
    bool mdc = active_section == PACKET_SECTION_MDC;
    const char *title = protocol_name(active_section);
    const char *const labels[ITEMS]={
        [PACKET_OFF]=mdc ? TR(STR_APPLY_MDC) : TR(STR_DATA_MODE), [EDIT_ID]=TR(STR_MDC_NUMBER),
        [EDIT_CALL]=TR(STR_MY_CALL), [EDIT_POS]=TR(STR_POSITION),
        [EDIT_TARGET]=TR(STR_TO_CALL), [EDIT_TEXT]=TR(STR_MESSAGE),
        [LAST_RX]=mdc ? TR(STR_LAST_RX) : TR(STR_RX_RECORDS)
    };
    unsigned count=section_count(active_section), start=section_cursor/LIST_ROWS*LIST_ROWS;
    draw_header_bar(notice ? notice : title,notice?1:section_cursor/LIST_ROWS+1,
                    notice?1:(count+LIST_ROWS-1)/LIST_ROWS);
    for (unsigned i=start;i<count && i<start+LIST_ROWS;++i) {
        unsigned item=section_item(active_section,i), y=16*(1+i-start);
        const char *label=labels[item];
        l=(Line){0};
        if (item == PACKET_OFF) {
            line_text(&l, mdc ? (mdc_send_id() ? TR(STR_MDC_TX_SHORT) : TR(STR_STATUS_RX_ONLY))
                              : aprs_operation(config.mode));
        }
        else if (item==EDIT_ID) { line_hex(&l,config.id>>8); line_hex(&l,config.id); }
        else if (item==EDIT_CALL && config.call[0]) line_text(&l,config.call);
        else if (item==EDIT_TARGET && config.target[0]) line_text(&l,config.target);
        else if (item==EDIT_POS && config.position[0]) {
            for (unsigned j=0;j<8;++j) line_char(&l,config.position[j]);
        } else if (item==EDIT_TEXT && config.text[0]) {
            for (unsigned j=0;j<7 && config.text[j];++j) line_char(&l,config.text[j]);
            if (strlen(config.text)>7) line_char(&l,'>');
        }
        else if (item==LAST_RX && mdc && mdc_seen) {
            line_hex(&l,mdc_last_id>>8); line_hex(&l,mdc_last_id);
        } else if (item==LAST_RX && !mdc) line_text(&l,">");
        else line_text(&l,"--");
        lcd_text(2,y,label);
        if (lcd_text_width(l.text)+lcd_text_width(label)<=120) lcd_right_text(126,y,l.text);
        if (i==section_cursor) lcd_highlight(y);
    }
}

static bool set_id(const char *s)
{
    if (strlen(s)!=4) return false;
    unsigned id=0;
    for (unsigned i=0; i<4; ++i) {
        unsigned c=s[i];
        if (c>='a' && c<='f') c-=32;
        if (c>='0' && c<='9') id=id*16+c-'0';
        else if (c>='A' && c<='F') id=id*16+c-'A'+10;
        else return false;
    }
    config.id=id;
    return true;
}

bool packet_command(char *line)
{
    if (!strcmp(line,"packet")) {
        Line out={0};
        line_text(&out,names[config.mode]);
        line_text(&out," ID=");
        line_hex(&out,config.id>>8);
        line_hex(&out,config.id);
        line_text(&out," CALL=");
        line_text(&out,config.call);
        line_text(&out," POS=");
        line_text(&out,config.position);
        line_text(&out," TO=");
        line_text(&out,config.target);
        line_text(&out,"\r\n");
        console_write(out.text);
        out=(Line){0};
        if (config.mode >= APRS_POSITION && station_count) {
            line_text(&out, aprs_tag(stations[0].kind));
            line_char(&out, ' ');
            line_text(&out, stations[0].from);
            line_char(&out, ' ');
            line_text(&out, stations[0].text);
        } else if (config.mode == MDC_ID && mdc_seen) {
            line_text(&out, "MDC ");
            line_hex(&out, mdc_last_id >> 8);
            line_hex(&out, mdc_last_id);
        } else {
            line_text(&out, "--");
        }
        line_text(&out,"\r\n");
        console_write(out.text);
        PacketStats st;
        radio_read_packet_stats(&st);
        out=(Line){0};
        line_text(&out,"STATIONS=");
        line_number(&out,station_count);
        line_text(&out," MSGS=");
        line_number(&out,message_count);
        line_text(&out," SYNC=");
        line_number(&out,st.syncs);
        line_text(&out," WORDS=");
        line_number(&out,st.words);
        line_text(&out," DECODED=");
        line_number(&out,st.decoded);
        line_text(&out,st.hf_listening ? " HF_RX=1 HF_OK=" : " HF_RX=0 HF_OK=");
        line_number(&out,st.hf_decoded);
        line_text(&out,"\r\n");
        console_write(out.text);
        out=(Line){0};
        line_text(&out,"HF_TUNED=");
        line_number(&out,st.hf_ready);
        line_text(&out," HF_FALLBACK=");
        line_number(&out,st.hf_fallback);
        line_text(&out,"\r\n");
        console_write(out.text);
        return true;
    }
    bool ok=false;
    if (!strncmp(line,"mdc id ",7)) ok=set_id(line+7);
    else if (!strncmp(line,"aprs call ",10)) {
        ok=aprs_call(line+10);
        if (ok) strcpy(config.call,line+10);
    } else if (!strncmp(line,"aprs pos ",9)) {
        ok=aprs_position(line+9);
        if (ok) strcpy(config.position,line+9);
    } else if (!strncmp(line,"aprs msg ",9)) {
        char *dest=line+9, *text=strchr(dest,' ');
        if (text) {
            *text++=0;
            ok=aprs_call(dest) && aprs_message(text);
            if (ok) {
                strcpy(config.target,dest);
                strcpy(config.text,text);
            }
        }
    } else return false;
    if (ok) selected=false;
    console_write(ok ? "OK select MDC / APRS in menu\r\n" : "ERR packet format\r\n");
    return true;
}

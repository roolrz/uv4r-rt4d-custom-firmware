#ifndef RADIO_UI_H
#define RADIO_UI_H

#include "app_tasks.h"
#include "console.h"
#include "cps.h"
#include "hf_trace.h"
#include "i18n.h"
#include "lcd.h"
#include "sms.h"

/* Private types and functions shared by the UI task modules. */
enum { LIST_ROWS = 3 };

typedef enum {
    TOOL_DISPLAY, TOOL_POWER, TOOL_LED, TOOL_DIAGNOSTICS, TOOL_CONSOLE, TOOL_CPS, TOOL_COUNT
} ToolItem;

typedef enum {
    MENU_CONTACTS, MENU_ZONES, MENU_CHANNELS, MENU_MESSAGES,
    MENU_CALL_LOG, MENU_PROGRAM, MENU_SETTINGS, MENU_ITEM_COUNT
} MenuItem;

typedef enum {
    RADIO_VFO,
    RADIO_VFO_DMR,
    RADIO_MEMORY_FM,
    RADIO_MEMORY_DMR,
    RADIO_MEMORY_YSF,
    RADIO_MEMORY_NXDN,
    RADIO_MEMORY_P25,
    RADIO_MEMORY_DSTAR,
    RADIO_MEMORY_M17
} RadioMode;
static inline bool radio_is_stream(RadioMode mode)
{
    return mode >= RADIO_MEMORY_YSF && mode <= RADIO_MEMORY_M17;
}
static inline const char *stream_name(RadioMode mode)
{
    switch (mode) {
    case RADIO_MEMORY_NXDN: return "NXDN";
    case RADIO_MEMORY_P25: return "P25";
    case RADIO_MEMORY_DSTAR: return "D-STAR";
    case RADIO_MEMORY_M17: return "M17";
    default: return "YSF";
    }
}
static inline const char *access_name(RadioMode mode)
{
    return mode == RADIO_MEMORY_NXDN    ? "RAN"
           : mode == RADIO_MEMORY_P25   ? "NAC"
           : mode == RADIO_MEMORY_M17   ? "CAN"
           : mode == RADIO_MEMORY_DSTAR ? "UR"
                                        : "DG-ID";
}
static inline bool radio_is_vfo(RadioMode mode)
{
    return mode == RADIO_VFO || mode == RADIO_VFO_DMR;
}
static inline bool radio_is_dmr(RadioMode mode)
{
    return mode == RADIO_VFO_DMR || mode == RADIO_MEMORY_DMR;
}
static inline bool radio_is_hf(RadioMode mode)
{
    return radio_is_dmr(mode) || radio_is_stream(mode);
}
static inline bool radio_hf_memory(RadioMode mode)
{
    return mode == RADIO_MEMORY_DMR || radio_is_stream(mode);
}
static inline RadioMode memory_mode(StockMode mode)
{
    if (mode >= STOCK_YSF && mode <= STOCK_M17) return (RadioMode)(RADIO_MEMORY_YSF + (mode - STOCK_YSF));
    return mode == STOCK_DMR ? RADIO_MEMORY_DMR : RADIO_MEMORY_FM;
}

typedef enum {
    CHANNEL_READY, CHANNEL_EMPTY, CHANNEL_UNSUPPORTED, CHANNEL_UNSUPPORTED_AM,
    CHANNEL_UNSUPPORTED_SSB, CHANNEL_READ_ERROR
} ChannelResult;
typedef enum {
    HOME, MENU, CHANNELS, FM_OPTIONS, SMS, TOOLS, INFO, CPS, DETAILS, ZONES, DMR_OPTIONS, DISPLAY_OPTIONS,
    DMR_DIRECTORY, STORE_CHANNEL, SERIAL_CONSOLE, PACKETS, PROGRAM, REPLY, STREAM_OPTIONS
} Screen;

typedef struct {
    StockChannel stock;
    char name[17];
} MemoryChannel;

typedef struct {
    uint32_t contact_id;
    uint8_t contact_type;
    uint8_t time_slot;
    uint8_t color_code;
} VfoDmr;

typedef struct {
    RadioMode mode;
    FmSettings vfo;
    VfoDmr vfo_dmr;
    FmSettings memory_fm;
    DmrProfile memory_dmr;
    MemoryChannel channel;
    unsigned slot;
    unsigned side;
    unsigned zone_index;
    bool digital_vfo;
    bool memory_valid;
    bool memory_scan;
    bool zone_active;
    StockZone zone;
} RadioView;

typedef struct {
    const uint16_t *slots;
    unsigned count;
} ChannelList;

typedef enum {
    FM_EDIT_STEP, FM_EDIT_SQL, FM_EDIT_BW, FM_EDIT_TX_FREQ, FM_EDIT_RX_TONE,
    FM_EDIT_TX_TONE, FM_EDIT_POWER, FM_EDIT_LIMIT, FM_EDIT_ADMIT, FM_EDIT_RX_ONLY, FM_EDIT_COUNT
} FmField;

typedef struct {
    unsigned cursor;
    unsigned value;
    unsigned count;
    bool editing;
    bool quick;
    bool tone_entry;
    bool follow;
    char entry[10];
    const char *error;
} FmEditor;

enum { DISPLAY_LANGUAGE, DISPLAY_BRIGHTNESS, DISPLAY_LIGHT_TIME, DISPLAY_CONTRAST, DISPLAY_AUTOLOCK, DISPLAY_COUNT };

typedef struct {
    unsigned values[DISPLAY_COUNT];
    unsigned cursor;
    unsigned value;
    bool editing;
} DisplaySettings;

typedef struct {
    SmsFolder folder;
    unsigned slot;
    unsigned count;
    bool confirm_delete;
    unsigned body_row;
    const char *notice;
    uint8_t record[SMS_RECORD_SIZE];
} SmsView;

typedef enum {
    DMR_EDIT_TARGET, DMR_EDIT_SLOT, DMR_EDIT_COLOR, DMR_EDIT_POWER,
    DMR_EDIT_PRESET, DMR_EDIT_COUNT
} DmrField;

typedef struct {
    uint8_t usable[(DMR_CONTACT_COUNT + 7) / 8];
    unsigned scanned;
    unsigned count;
    unsigned cursor;
    unsigned log_head;
    unsigned empty_run;
    unsigned cache_start;
    bool cache_valid;
    bool calls;
    DmrLogPeer last_peer;
    union {
        DmrLogPeer logs[LIST_ROWS];
        DmrContact contacts[LIST_ROWS];
    } page;
} DmrDirectory;

typedef FmEditor DmrEditor;

typedef enum { CONSOLE_CONTINUE, CONSOLE_EXIT, CONSOLE_FLASH_REQUEST, CONSOLE_CHANNEL_STORED } ConsoleResult;

typedef struct {
    char text[144];
    unsigned length;
} Line;

uint8_t *ui_sector_buffer(void);
HfTraceFrame *ui_trace_frame(void);
void vfo_store_clear_pending(void);
RadioConfig configure_stock(void);
const uint8_t *ui_stock_settings(void);
const uint8_t *ui_stock_state(void);
const uint8_t *ui_flash_id(void);
bool index_channels(void);
void reset_channel_index(void);
bool channels_indexing(void);
bool channel_pending(unsigned slot);
bool index_zones(void);
unsigned indexed_zone_count(void);
unsigned indexed_zone_id(unsigned row);
const char *indexed_zone_name(unsigned row);

void messages_init(SmsIo io);
bool messages_pending(void);

bool read_stock(uint32_t address, uint8_t *out, size_t size);
bool write_cps_sector(uint32_t address, const uint8_t data[CPS_SECTOR_SIZE]);
bool save_new_fm_channel(unsigned slot, const FmSettings *fm);
bool save_working_vfo(const RadioView *view);
ChannelList channel_list(const RadioView *view);
unsigned channel_index(ChannelList list, unsigned slot);
ChannelResult read_channel(unsigned slot, MemoryChannel *channel);
ChannelResult select_channel(RadioView *view, unsigned slot, bool scanning);
ChannelResult activate_zone(RadioView *view, unsigned index);
RadioView *restore_selection(RadioView sides[2]);
bool remember_selection(const RadioView *view);
ChannelResult step_memory(RadioView *view, bool next, bool scanning);
FmSettings *fm_settings(RadioView *view);
const char *fm_power_label(FmPower power);
FmPower dmr_power(const RadioView *view);
const DmrProfile *active_dmr_profile(const RadioView *view);
void sync_vfo_dmr(RadioView *view);
void power_load(uint8_t *scratch);
bool follows_user(const RadioView *view);
FmPower user_power(void);
void sync_power(RadioView *view);
void cycle_power(RadioView *view);
const char *save_user_power(RadioView *view, FmPower level);
const char *save_power(RadioView *view, bool follow, FmPower level);
void request_dmr_profile(const DmrProfile *profile);

void line_char(Line *line, char c);
void line_text(Line *line, const char *text);
void line_number(Line *line, uint32_t number);
void line_hex(Line *line, uint8_t value);
void line_nac(Line *line, unsigned value);
void line_frequency(Line *line, uint32_t frequency);
void line_tone(Line *line, RadioTone tone);
void line_step(Line *line, unsigned step);
void line_slot(Line *line, unsigned slot);

void draw_line(unsigned y, Line *line);
unsigned choice_start(unsigned focus, unsigned count);
void choice_row(unsigned row, const char *label, bool current, bool focused);
void input_box(const char *value);
void draw_power_options(const char *title, unsigned current, unsigned focus, const char *error);
void draw_header_bar(const char *title, unsigned page, unsigned pages);
void draw_info(bool counters);
typedef struct {
    const FmStatus *fm;
    const DmrStatus *dmr;
    const char *entry;
    const char *notice;
    bool locked;
    bool monitoring;
    bool reply;
} HomeViewState;

void packet_ui_load(uint8_t *scratch);
bool append_packet_mode(unsigned offset, const uint8_t entry[4]);
bool packet_ui_refresh(RadioView *, PacketConfig *);
void packet_menu_open(Screen from);
const char *signaling_name(PacketMode mode);
void packet_log_open(Screen from);
void packet_aprs_lists_open(Screen from);
void packet_inbox_open(Screen from);
bool packet_popup_active(void);
void packet_popup_dismiss(void);
void packet_popup_open_detail(Screen from);
void draw_packet_popup(void);
PacketMode packet_active_mode(void);
const char *channel_signal(unsigned slot);
Screen packet_menu_key(RadioView *, uint32_t, const char **);
void draw_packets(const RadioView *view, const char *notice);
bool packet_command(char *);
bool draw_packet_banner(unsigned y);
void draw_reply(const Hf6853Call *call, bool group);
void draw_home(const RadioView *view, const HomeViewState *state);
unsigned menu_item_count(RadioMode mode);
MenuItem menu_item_at(RadioMode mode, unsigned index);
void draw_menu(unsigned cursor, RadioMode mode, PacketMode packet_mode);
unsigned program_item_count(RadioMode mode, PacketMode packet_mode);
typedef struct {
    unsigned cursor, value, digits;
    bool editing;
    Screen previous;
} StreamEditor;

void draw_stream_options(const RadioView *view, const StreamEditor *editor);
bool handle_stream_editor(RadioView *view, StreamEditor *editor, uint32_t pressed);
void draw_program(unsigned cursor, RadioMode mode, PacketMode packet_mode, const char *notice);
void draw_tools(unsigned cursor, bool led_enabled, const char *notice);
void draw_store_channel(const char *entry, const char *notice);
void draw_serial_console(bool ready, bool live);
void draw_channels(const RadioView *view, unsigned cursor, bool indexing, const char *notice);
void draw_zones(unsigned cursor, const char *notice);
void draw_details(RadioView *view);
void draw_cps(bool ready, bool restart, const Cps *cps);

int key_digit(uint32_t pressed);
unsigned move_selection(unsigned selected, unsigned count, uint32_t pressed);
void enter_digit(char entry[10], unsigned *count, unsigned digit, bool vfo);
uint32_t parse_entry(const char *entry, unsigned base);
const char *channel_error(ChannelResult result);
bool confirm_entry(RadioView *view, const char *entry, unsigned count, const char **notice);
bool handle_fm_editor(FmEditor *editor, RadioView *view, uint32_t pressed);
bool handle_display_options(DisplaySettings *display, uint32_t pressed);
bool handle_dmr_editor(DmrEditor *editor, RadioView *view, uint32_t pressed);
bool directory_scan(DmrDirectory *dir);
bool select_directory_target(const DmrDirectory *dir, RadioView *view);
void draw_fm_options(const RadioView *view, const FmEditor *editor);
void draw_display_options(const DisplaySettings *display, const char *notice);
void draw_dmr_directory(DmrDirectory *dir, const char *notice);
void draw_dmr_options(const RadioView *view, const DmrEditor *editor);

void load_sms_view(SmsView *view);
bool handle_sms_key(SmsView *view, uint32_t pressed);
void draw_sms(SmsView *view);

void set_service_uart(bool enabled);
void write_radio_status(const RadioView *view, const FmSettings *fm_config, const FmStatus *fm,
                               const char *rf, Screen screen, uint32_t keys);
void console_write(const char *text);
bool console_input_ready(Console *console, uint32_t *previous_losses);
ConsoleResult console_command(Console *console, RadioView *view, const FmStatus *fm, const DmrStatus *dmr);
const char *fm_state(const FmSettings *settings, const FmStatus *status);
const char *dmr_state(const DmrStatus *status);

#endif

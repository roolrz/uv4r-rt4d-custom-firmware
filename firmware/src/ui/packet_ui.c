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

static PacketReport latest, inbox;
static TickType_t received_at;
static bool fresh;
static unsigned cursor, page;
static RadioMode selected_mode;
static uint32_t selected_rx, selected_tx;
static unsigned selected_side, selected_slot;
static const char *const names[] = {"OFF","MDC1200","APRS POS","APRS MSG","APRS RX"};

enum {
    LAST_RX = APRS_LISTEN+1, INBOX, EDIT_ID, EDIT_CALL, EDIT_POS, EDIT_TARGET, EDIT_TEXT, ITEMS
};
static struct {
    char value[APRS_TEXT+1];
    bool active, alpha, south, west;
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
            selected=false;
            *notice=TR(STR_SAVED_IN_RAM);
        } else *notice=TR(STR_INVALID_FORMAT);
    } else if (key & KEY_STAR) {
        if (len) editor.value[len-1]=0;
    } else if (cursor==EDIT_POS && (key & KEY_UP)) editor.south=!editor.south;
    else if (cursor==EDIT_POS && (key & KEY_DOWN)) editor.west=!editor.west;
    else if (cursor!=EDIT_POS && (key & KEY_HASH)) editor.alpha=!editor.alpha;
    else if (d>=0) {
        const char *group=letters[d];
        if (editor.alpha && d==editor.last_key && len && now-editor.last_press<pdMS_TO_TICKS(700)) {
            const char *at=strchr(group,editor.value[len-1]);
            editor.value[len-1]=at && at[1] ? at[1] : group[0];
        } else if (len<limit) {
            editor.value[len]=editor.alpha ? group[0] : '0'+d;
        }
    }
    editor.last_key=d;
    editor.last_press=now;
}

static void draw_edit(const char *notice)
{
    const char *const titles[] = {
        "MDC ID", TR(STR_MY_CALL), "DDMMmm DDDMMmm", TR(STR_TO_CALL), TR(STR_MESSAGE)
    };
    lcd_text(2,0,notice ? notice : titles[cursor-EDIT_ID]);
    lcd_rect(0,15,128,1);
    unsigned n=strlen(editor.value);
    const char *text=editor.value+(n>32 ? n-32 : 0);
    char line[17]={0};
    memcpy(line,text,strlen(text)>16 ? 16 : strlen(text));
    lcd_text(2,16,line);
    if (strlen(text)>16) lcd_text(2,32,text+16);
    if (cursor==EDIT_POS) {
        lcd_text(2,48,editor.south ? "UP S" : "UP N");
        lcd_text(56,48,editor.west ? "DN W" : "DN E");
    } else lcd_text(2,48,editor.alpha ? "ABC #123 *DEL" : "123 #ABC *DEL");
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
    if (mode != PACKET_OFF && (view->mode == RADIO_MEMORY_DMR || view->memory_scan || fm->scan))
        return TR(STR_SELECT_FM);
    const char *reason=requirements(view,mode);
    if (reason) return reason;
    blocked=NULL;
    selected = true;
    config.mode = mode;
    selected_mode = view->mode;
    selected_rx_only = fm->receive_only;
    selected_rx = fm->frequency_10hz;
    selected_tx = fm->tx_10hz;
    selected_slot = view->slot;
    selected_side = view->side;
    return NULL;
}

void packet_ui_refresh(RadioView *view, PacketConfig *next)
{
    FmSettings *fm = fm_settings(view);
    if (view->memory_scan || fm->scan) {
        selected = false;
        config.mode = PACKET_OFF;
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
    }
    *next = config;
    uint32_t previous=latest.serial;
    radio_read_packet(&latest);
    if (latest.serial!=previous) {
        if (latest.kind==APRS_MESSAGE) inbox=latest;
        received_at=xTaskGetTickCount();
        fresh=true;
    }
    if (config.mode==PACKET_OFF || xTaskGetTickCount()-received_at>pdMS_TO_TICKS(10000)) fresh=false;
}

static void describe(Line *l, const PacketReport *r)
{
    if (r->kind==MDC_ID) {
        line_text(l,"MDC ");
        line_hex(l,r->id>>8);
        line_hex(l,r->id);
    } else if (r->kind!=PACKET_OFF) {
        line_text(l,r->kind==APRS_MESSAGE ? "MSG " : "POS ");
        line_text(l,r->from);
    } else line_text(l,"--");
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
        if (!config.id) line_text(&l," RX");
        if (fresh && latest.kind==MDC_ID) {
            line_text(&l," <");
            line_hex(&l,latest.id>>8);
            line_hex(&l,latest.id);
        }
    } else if (fresh && (latest.kind==APRS_POSITION || latest.kind==APRS_MESSAGE)) {
        l = (Line){0};
        describe(&l,&latest);
        line_text(&l,config.mode==APRS_POSITION ? " P" : config.mode==APRS_MESSAGE ? " M" : " R");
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
    static const char *const tags[]={"FM","MDC","POS","MSG","RX"};
    return tags[packet_mode(&channels,&mdc_channels,slot)];
}

static Screen previous_screen;
static bool log_only;

PacketMode packet_active_mode(void)
{
    return config.mode;
}

void packet_menu_open(Screen from)
{
    previous_screen=from;
    editor.active=false;
    log_only=false;
    cursor=config.mode;
    page=0;
}

void packet_log_open(Screen from)
{
    previous_screen=from;
    editor.active=false;
    log_only=true;
    cursor=latest.serial ? LAST_RX : inbox.serial ? INBOX : LAST_RX;
    page=1;
}

Screen packet_menu_key(RadioView *view, uint32_t key, const char **notice)
{
    if (editor.active) edit_key(key,notice);
    else if (page) {
        if (key & KEY_BACK) {
            if (log_only) return previous_screen;
            page=0;
        } else if (key & KEY_MENU) {
            if (log_only) {
                cursor = cursor == LAST_RX ? INBOX : LAST_RX;
                page = 1;
            } else {
                page = 0;
            }
        } else if (key & (KEY_UP|KEY_DOWN)) {
            if (strlen(cursor==INBOX ? inbox.text : latest.text)>48)
                page=3-page;
            else if (log_only)
                cursor = cursor == LAST_RX ? INBOX : LAST_RX;
        }
    } else if ((key & KEY_HASH) && cursor<=APRS_LISTEN) {
        PacketMode mode=(PacketMode)cursor;
        if (view->mode!=RADIO_MEMORY_FM || view->memory_scan)
            *notice=TR(STR_SELECT_FM_CHANNEL);
        else if (!modes_ok || (channels.next>=MODES_SIZE && packet_mode(&channels,&mdc_channels,view->slot)!=cursor))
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
    } else if (key & KEY_BACK) return previous_screen;
    else if (key & (KEY_UP|KEY_DOWN)) cursor=move_selection(cursor,ITEMS,key);
    else if (key & KEY_MENU) {
        if (cursor==LAST_RX || cursor==INBOX) page=1;
        else if (cursor>=EDIT_ID) begin_edit();
        else {
            *notice=select_mode(view,(PacketMode)cursor);
            if (!*notice) return HOME;
        }
    }
    return PACKETS;
}

void draw_packets(const RadioView *view, const char *notice)
{
    Line l={0};
    if (editor.active) {
        draw_edit(notice);
        return;
    }
    const PacketReport *report=cursor==INBOX ? &inbox : &latest;
    if (page) {
        if (!report->serial) {
            draw_header_bar(cursor==INBOX ? TR(STR_LAST_MSG) : TR(STR_LAST_RX), 1u, 1u);
            lcd_text(2,16,TR(STR_NO_PACKETS));
            lcd_text(2,48,TR(STR_BACK_TO_EXIT));
            return;
        }
        if (strlen(report->text)<=48) page=1;
        describe(&l,report);
        draw_header_bar(l.text, 1u, 1u);
        l.length=0;
        l.text[0]='\0';
        unsigned start=(page-1)*48;
        for (unsigned i=0; i<48 && i+start<strlen(report->text); ++i) {
            line_char(&l,report->text[start+i]);
            if (i%16==15) draw_line(16+i/16*16,&l);
        }
        if (l.length) draw_line(16+((strlen(report->text)-start)/16)*16,&l);
        return;
    }
    lcd_text(2,0,notice ? notice : "MDC / APRS");
    lcd_rect(0,15,128,1);
    const char *const labels[] = {TR(STR_VOICE),"MDC1200",TR(STR_APRS_POSITION),
        TR(STR_APRS_MESSAGE),TR(STR_APRS_RX_ONLY),
        TR(STR_LAST_RX),TR(STR_LAST_MSG),"MDC ID",
        TR(STR_MY_CALL),TR(STR_POSITION),TR(STR_TO_CALL),TR(STR_MESSAGE)};
    lcd_text(2,16,labels[cursor]);
    lcd_highlight(16);
    const char *reason=cursor<=APRS_LISTEN ? requirements(view,(PacketMode)cursor) : NULL;
    if (cursor<=APRS_LISTEN && view->mode==RADIO_MEMORY_DMR) line_text(&l,TR(STR_SELECT_FM));
    else if (reason) line_text(&l,reason);
    else if (cursor==APRS_MESSAGE) line_text(&l,config.target);
    else if (cursor==APRS_LISTEN) line_text(&l,TR(STR_PACKET_RX_ONLY));
    else if (cursor==PACKET_OFF) line_text(&l,TR(STR_PTT_VOICE));
    else if (cursor==MDC_ID || cursor==EDIT_ID) {
        if (config.id) {
            line_text(&l,"ID ");
            line_hex(&l,config.id>>8);
            line_hex(&l,config.id);
        } else line_text(&l,TR(STR_PACKET_RX_ONLY));
    } else if (cursor==LAST_RX || cursor==INBOX) describe(&l,report);
    else if (cursor==EDIT_TEXT) {
        for (unsigned i=0; i<16 && config.text[i]; ++i) line_char(&l,config.text[i]);
    } else if (cursor==EDIT_POS && config.position[0]) {
        for (unsigned i=0; i<8; ++i) line_char(&l,config.position[i]);
    } else if (cursor==EDIT_TARGET) line_text(&l,config.target);
    else if (cursor!=PACKET_OFF) line_text(&l,config.call);
    draw_line(32,&l);
    if (cursor<=APRS_LISTEN)
        lcd_text(2,48,view->mode==RADIO_MEMORY_FM ? TR(STR_OK_TEMP_HASH_SAVE) :
                                                 TR(STR_OK_TEMPORARY));
    else if (cursor==EDIT_POS && config.position[0]) lcd_text(2,48,config.position+9);
    else lcd_text(2,48,TR(STR_UP_DN_MENU_OK));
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
        describe(&out,&latest);
        line_char(&out,' ');
        line_text(&out,latest.to);
        line_char(&out,' ');
        line_text(&out,latest.text);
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

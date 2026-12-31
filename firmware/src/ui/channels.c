#include "ui.h"
#include "vfo_store.h"
#include "power_store.h"
#include "packet_store.h"
#include "resume.h"

#include <string.h>

static FmCalibration fm_calibration;
static uint8_t stock_settings[DMR_SETTINGS_SIZE] = {
    [STOCK_LIGHT_ENABLED] = 1, [STOCK_BRIGHTNESS] = 4, [STOCK_LIGHT_TIME] = 3,
    [STOCK_CONTRAST] = 8,
    [STOCK_SQUELCH] = 4, [STOCK_MIC_GAIN] = 15, [STOCK_AF_GAIN] = 55,
    [STOCK_GLITCH_LEVEL] = 6,
    [STOCK_DMR_RADIO_ID] = 1, [STOCK_DMR_RX_LEVEL] = 17, [STOCK_DMR_TX_LEVEL] = 17, [STOCK_DMR_SETTING_4D] = 4
};
static uint8_t stock_submode;
static uint8_t stock_state[STOCK_STATE_SIZE] = {[5] = FM_DEFAULT_STEP};
static bool stock_settings_valid;
static bool primary_settings;
static PowerStore powers;
static bool power_writable;

static uint8_t flash_id[3];
static bool flash_present;
static const FmSettings default_vfo = {
    .frequency_10hz = FM_DEFAULT_10HZ, .tx_limit_ms = 60000, .step = FM_DEFAULT_STEP, .squelch = 4
};

static VfoStore vfo_store;
static ResumeLog resume_log;
static Selection last_selection;

static uint16_t usable_slots[STOCK_CHANNEL_COUNT];
static unsigned usable_count;
static uint8_t zone_ids[STOCK_ZONE_COUNT];
static unsigned zone_count;
/* Both buffers are owned by the UI task. Zone records are larger than one LCD page. */
static StockZone zone_work;
static uint8_t zone_record[STOCK_ZONE_SIZE];

static unsigned scan_slot;
static unsigned index_read_failures;
static unsigned scan_zone;

bool read_stock(uint32_t address, uint8_t *out, size_t size)
{
    if (flash_present) {
        for (unsigned attempt = 0; attempt < 3; ++attempt) {
            if (board_flash_read(flash_id, address, out, size)) {
                return true;
            }
        }
    }
    return false;
}

static bool program_sms_nor(uint32_t address, const uint8_t *data, size_t size)
{
    return flash_present && address >= SMS_PRESET_BASE && address < SMS_INBOX_BASE &&
           size <= SMS_INBOX_BASE - address && board_flash_program_page(flash_id, address, data, size);
}

static bool erase_sms_nor(uint32_t address)
{
    return flash_present && address == SMS_PRESET_BASE && board_flash_erase_sector(flash_id, address);
}

static bool program_vfo_nor(uint32_t address, const uint8_t *data, size_t size)
{
    uint32_t end = STOCK_VFO_BASE + VFO_NOR_SECTOR;
    return flash_present && address >= STOCK_VFO_BASE && address < end && size <= end - address &&
           board_flash_program_page(flash_id, address, data, size);
}

static bool erase_vfo_nor(uint32_t address)
{
    return flash_present && address == STOCK_VFO_BASE && board_flash_erase_sector(flash_id, address);
}

bool write_cps_sector(uint32_t address, const uint8_t data[CPS_SECTOR_SIZE])
{
    if (!flash_present || !cps_writable_sector(address) || !board_flash_erase_sector(flash_id, address)) {
        return false;
    }
    for (unsigned offset = 0; offset < CPS_SECTOR_SIZE; offset += VFO_NOR_PAGE) {
        uint8_t verify[VFO_NOR_PAGE];
        uint32_t page = address + offset;
        if (!board_flash_program_page(flash_id, page, data + offset, sizeof verify) ||
            !read_stock(page, verify, sizeof verify) || memcmp(verify, data + offset, sizeof verify) != 0) {
            return false;
        }
    }
    return true;
}

static void load_radio_settings(void)
{
    /* Stock 0x08010AE4 validates the primary and backup configuration headers. */
    uint8_t candidate[DMR_SETTINGS_SIZE];
    for (uint32_t address = 0x2000; address <= 0x3000; address += NOR_SECTOR_SIZE) {
        if (read_stock(address, candidate, sizeof candidate)) {
            uint16_t marker = stock_le16(candidate + 12);
            if (marker == 0xabcd || marker == 0x1111 || marker == 0x2222) {
                for (size_t i = 0; i < sizeof candidate; ++i) {
                    stock_settings[i] = candidate[i];
                }
                primary_settings = address == 0x2000;
                stock_settings_valid = true;
                break;
            }
        }
    }
    fm_calibration.mic_gain = stock_settings[STOCK_MIC_GAIN];
    fm_calibration.af_gain = stock_settings[STOCK_AF_GAIN];
    fm_calibration.glitch_level = stock_settings[STOCK_GLITCH_LEVEL];
}

static bool fm_channel_supported(const StockChannel *channel)
{
    FmBand band;
    return channel->mode == STOCK_ANALOG && !channel->transmit_only && channel->modulation == 0 &&
           channel->signaling < 4 &&
           radio_tone_valid(channel->rx_tone) && fm_band(channel->rx_10hz, &band);
}

static void load_fm_channel(FmSettings *settings, const StockChannel *stock)
{
    settings->frequency_10hz = stock->rx_10hz;
    settings->tx_10hz = stock->tx_10hz;
    settings->tx_limit_ms = stock->tx_limit_ms;
    settings->narrow = stock->narrow;
    settings->rx_tone = stock->rx_tone;
    settings->tx_tone = stock->tx_tone;
    settings->tx_admit = stock->tx_admit;
    settings->power = stock->power ? FM_POWER_HIGH : FM_POWER_LOW;
    settings->receive_only = stock->receive_only;
}

static void load_stock_settings(void)
{
    fm_calibration = fm_factory_calibration;
    flash_present = board_flash_id(flash_id);
    if (!flash_present) {
        return;
    }

    /* Stock 0x08012394 checks the primary, then backup sector, then ROM defaults. */
    for (uint32_t sector = 0; sector <= NOR_SECTOR_SIZE; sector += NOR_SECTOR_SIZE) {
        FmCalibration candidate = {0};
        if (!board_flash_read(flash_id, sector, candidate.header, sizeof candidate.header) ||
            candidate.header[0] != FM_CAL_MAGIC) {
            continue;
        }
        if (board_flash_read(flash_id, sector + FM_CAL_HEADER_SIZE,
                             candidate.row[FM_VHF], sizeof candidate.row[FM_VHF]) &&
            board_flash_read(flash_id, sector + FM_CAL_HEADER_SIZE + FM_CAL_ROW_SIZE,
                             candidate.row[FM_UHF], sizeof candidate.row[FM_UHF])) {
            candidate.from_flash = true;
            fm_calibration = candidate;
            break;
        }
    }
    load_radio_settings();

    /* The state record follows the two VFO records on the primary and backup sectors. */
    if (!read_stock(STOCK_STATE_BASE, stock_state, sizeof stock_state) || stock_state[1] > 1u) {
        memset(stock_state, 0xff, sizeof stock_state);
        if (!read_stock(STOCK_STATE_BASE + NOR_SECTOR_SIZE, stock_state, sizeof stock_state) || stock_state[1] > 1u) {
            memset(stock_state, 0, sizeof stock_state);
            stock_state[5] = FM_DEFAULT_STEP;
        }
    }
    stock_submode = stock_state[2];

}

static FmSettings base_fm_settings(void)
{
    FmSettings settings = default_vfo;
    settings.squelch = stock_settings[STOCK_SQUELCH] % (FM_SQL_MAX + 1u);
    if (stock_state[5] < FM_STEP_COUNT) {
        settings.step = stock_state[5];
    }
    return settings;
}

static DmrProfile vfo_dmr_buf;

static void init_vfo_dmr(VfoDmr *vfo_dmr)
{
    *vfo_dmr = (VfoDmr){
        .contact_id = 0x00000009u,
        .contact_type = 2u,
        .time_slot = 1u,
        .color_code = 1u
    };
    DmrContact contact;
    for (unsigned i = 0; i < 8u; ++i) {
        if (dmr_read_contact(read_stock, i, &contact)) {
            vfo_dmr->contact_id = contact.id;
            vfo_dmr->contact_type = contact.type;
            break;
        }
    }
}

static void build_vfo_dmr(const RadioView *view, DmrProfile *profile)
{
    uint32_t rx_10hz = view->vfo.frequency_10hz;
    uint32_t tx_10hz = view->vfo.tx_10hz ? view->vfo.tx_10hz : rx_10hz;
    FmBand rx_band, tx_band;
    bool band_ok = fm_band(rx_10hz, &rx_band) && fm_band(tx_10hz, &tx_band) && rx_band == tx_band;
    uint32_t radio_id = stock_le32(stock_settings + STOCK_DMR_RADIO_ID);
    bool id_ok = radio_id >= 1u && radio_id <= 0x16777215u;
    if (!id_ok) {
        radio_id = 1u;
    }
    *profile = (DmrProfile){
        .channel = {
            .mode = STOCK_DMR,
            .rx_10hz = rx_10hz,
            .tx_10hz = tx_10hz,
            .tx_limit_ms = view->vfo.tx_limit_ms,
            .power = view->vfo.power == FM_POWER_HIGH,
            .receive_only = view->vfo.receive_only,
            .time_slot = view->vfo_dmr.time_slot == 2u ? 2u : 1u,
            .color_code = view->vfo_dmr.color_code & 0x0fu,
        },
        .radio_id = radio_id,
        .contact_id = view->vfo_dmr.contact_id ? view->vfo_dmr.contact_id : 0x00000009u,
        .contact_type = view->vfo_dmr.contact_type ? view->vfo_dmr.contact_type : 2u,
        .tx_level = stock_settings[STOCK_DMR_TX_LEVEL] % 25u,
        .rx_level = stock_settings[STOCK_DMR_RX_LEVEL] % 25u,
        .setting_4d = stock_settings[STOCK_DMR_SETTING_4D] % 17u,
        .setting_55 = 1u + (stock_settings[STOCK_DMR_SETTING_55] & 1u),
        .setting_5d = stock_settings[STOCK_DMR_SETTING_5D] & 1u,
        .setting_0c = stock_submode == 1u ? 0u : stock_settings[STOCK_DMR_SETTING_0C],
        .mic = {stock_settings[STOCK_DMR_MIC_0], stock_settings[STOCK_DMR_MIC_1]},
        .tx_permitted = id_ok && !view->vfo.receive_only && band_ok &&
                        stock_tx_frequency_allowed(stock_settings, tx_10hz),
        .ultra_low = view->vfo.power == FM_POWER_ULTRA_LOW
    };
}

const DmrProfile *active_dmr_profile(const RadioView *view)
{
    if (view->mode == RADIO_VFO_DMR) {
        build_vfo_dmr(view, &vfo_dmr_buf);
        return &vfo_dmr_buf;
    }
    return &view->memory_dmr;
}

void sync_vfo_dmr(RadioView *view)
{
    build_vfo_dmr(view, &vfo_dmr_buf);
    request_dmr_profile(&vfo_dmr_buf);
}

static void read_vfo(FmSettings *settings, VfoDmr *vfo_dmr, unsigned side)
{
    uint8_t record[STOCK_RECORD_SIZE];
    StockChannel channel;
    *settings = base_fm_settings();
    init_vfo_dmr(vfo_dmr);
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        unsigned slot = side ^ attempt;
        for (unsigned copy = 0; copy < 2; ++copy) {
            uint32_t address = STOCK_VFO_BASE + slot * STOCK_RECORD_SIZE + copy * VFO_NOR_SECTOR;
            if (read_stock(address, record, sizeof record) && stock_channel_decode(&channel, record)) {
                if (fm_channel_supported(&channel)) {
                    load_fm_channel(settings, &channel);
                    return;
                }
                FmBand band;
                if (channel.mode == STOCK_DMR && fm_band(channel.rx_10hz, &band)) {
                    settings->frequency_10hz = channel.rx_10hz;
                    settings->tx_10hz = channel.tx_10hz != channel.rx_10hz ? channel.tx_10hz : 0u;
                    settings->power = channel.power ? FM_POWER_HIGH : FM_POWER_LOW;
                    vfo_dmr->time_slot = channel.time_slot == 2u ? 2u : 1u;
                    vfo_dmr->color_code = channel.color_code & 0x0fu;
                    DmrContact contact;
                    if (dmr_read_contact(read_stock, channel.contact, &contact)) {
                        vfo_dmr->contact_id = contact.id;
                        vfo_dmr->contact_type = contact.type;
                    }
                    return;
                }
            }
        }
    }
}

static void encode_working_fm(uint8_t record[STOCK_RECORD_SIZE], const FmSettings *fm)
{
    StockChannel channel = {
        .rx_10hz = fm->frequency_10hz,
        .tx_10hz = fm->tx_10hz ? fm->tx_10hz : fm->frequency_10hz,
        .tx_limit_ms = fm->tx_limit_ms,
        .power = fm->power == FM_POWER_HIGH,
        .tx_admit = fm->tx_admit,
        .receive_only = fm->receive_only,
        .narrow = fm->narrow,
        .rx_tone = fm->rx_tone,
        .tx_tone = fm->tx_tone
    };
    stock_fm_encode(record, &channel);
}

static bool program_channel_nor(uint32_t address, const uint8_t *data, size_t size)
{
    uint32_t end = STOCK_CHANNEL_BASE + STOCK_CHANNEL_COUNT * STOCK_RECORD_SIZE;
    return flash_present && address >= STOCK_CHANNEL_BASE && address < end && size <= end - address &&
           board_flash_program_page(flash_id, address, data, size);
}

bool save_new_fm_channel(unsigned slot, const FmSettings *fm)
{
    if (fm->power == FM_POWER_ULTRA_LOW) {
        return false;
    }
    uint8_t record[STOCK_RECORD_SIZE] = {0};
    Line line = {0};
    line_text(&line, "FM ");
    line_frequency(&line, fm->frequency_10hz);
    memcpy(record + 0x20, line.text, line.length);
    encode_working_fm(record, fm);
    return stock_save_new_channel(slot, record, read_stock, program_channel_nor);
}

void vfo_store_clear_pending(void)
{
    vfo_store.pending = false;
}

bool save_working_vfo(const RadioView *view)
{
    const FmSettings *fm = &view->vfo;
    if (fm->power == FM_POWER_ULTRA_LOW) {
        return false;
    }
    uint8_t records[2][STOCK_RECORD_SIZE];
    if (vfo_store.pending) {
        memcpy(records, vfo_store.sector, sizeof records);
    } else if (!read_stock(STOCK_VFO_BASE, &records[0][0], sizeof records)) {
        return false;
    }
    uint8_t *record = records[view->side];
    StockChannel old;
    if (!stock_channel_decode(&old, record) || !fm_channel_supported(&old)) {
        memset(record, 0, STOCK_RECORD_SIZE);
    }
    encode_working_fm(record, fm);
    uint8_t state[STOCK_STATE_SIZE];
    memcpy(state, stock_state, sizeof state);
    state[1] = (uint8_t)view->side;
    state[5] = fm->step;
    state[0x14 + view->side] = 0;
    if (!vfo_store_save(&vfo_store, records, state)) {
        return false;
    }
    memcpy(stock_state, state, sizeof stock_state);
    return true;
}

ChannelList channel_list(const RadioView *view)
{
    if (view->zone_active) {
        return (ChannelList){view->zone.members, view->zone.count};
    }
    return (ChannelList){usable_slots, usable_count};
}

unsigned channel_index(ChannelList list, unsigned slot)
{
    for (unsigned i = 0; i < list.count; ++i) {
        if (list.slots[i] == slot) {
            return i;
        }
    }
    return list.count;
}

static ChannelResult read_zone(unsigned index, StockZone *zone)
{
    if (index >= STOCK_ZONE_COUNT) {
        return CHANNEL_EMPTY;
    }
    if (!read_stock(STOCK_ZONE_BASE + index * STOCK_ZONE_SIZE, zone_record, sizeof zone_record)) {
        return CHANNEL_READ_ERROR;
    }
    return stock_zone_decode(zone, zone_record) ? CHANNEL_READY : CHANNEL_EMPTY;
}

ChannelResult read_channel(unsigned slot, MemoryChannel *channel)
{
    uint8_t bytes[STOCK_RECORD_SIZE];
    if (slot >= STOCK_CHANNEL_COUNT) {
        return CHANNEL_EMPTY;
    }
    if (!read_stock(STOCK_CHANNEL_BASE + STOCK_RECORD_SIZE * slot, bytes, sizeof bytes)) {
        return CHANNEL_READ_ERROR;
    }
    if (bytes[0] == 0xffu) {
        return CHANNEL_EMPTY;
    }
    if (!stock_channel_decode(&channel->stock, bytes)) {
        return CHANNEL_UNSUPPORTED;
    }

    unsigned length = 0;
    for (; length < sizeof channel->name - 1u && bytes[0x20 + length] &&
         bytes[0x20 + length] != 0xffu; ++length) {
        channel->name[length] = (char)bytes[0x20 + length];
    }
    while (length && channel->name[length - 1u] == ' ') {
        --length;
    }
    channel->name[length] = '\0';
    return CHANNEL_READY;
}

static ChannelResult load_usable_channel(unsigned slot, MemoryChannel *channel, DmrProfile *digital)
{
    ChannelResult result = read_channel(slot, channel);
    if (result != CHANNEL_READY) {
        return result;
    }
    if (fm_channel_supported(&channel->stock)) {
        return CHANNEL_READY;
    }
    if (channel->stock.mode == STOCK_ANALOG) {
        /* V3.16 displays these modulation values at 0x0800B7A0–0x0800B7DA. */
        if (channel->stock.modulation == 1u) {
            return CHANNEL_UNSUPPORTED_AM;
        }
        if (channel->stock.modulation == 2u) {
            return CHANNEL_UNSUPPORTED_SSB;
        }
    }
    if (channel->stock.mode >= STOCK_YSF) {
        const StockChannel *ch = &channel->stock;
        *digital = (DmrProfile){
            .channel = *ch,
            .tx_permitted = !ch->receive_only && (ch->mode != STOCK_YSF || ch->ysf.call[0]) &&
                            stock_tx_frequency_allowed(stock_settings, ch->tx_10hz)
        };
        return CHANNEL_READY;
    }
    if (channel->stock.mode == STOCK_DMR) {
        switch (dmr_load(digital, &channel->stock, stock_settings, stock_submode, read_stock)) {
        case DMR_PROFILE_READY: return CHANNEL_READY;
        case DMR_PROFILE_READ_ERROR: return CHANNEL_READ_ERROR;
        case DMR_PROFILE_UNSUPPORTED: break;
        }
    }
    return CHANNEL_UNSUPPORTED;
}

ChannelResult select_channel(RadioView *view, unsigned slot, bool scanning)
{
    MemoryChannel channel;
    DmrProfile digital;
    ChannelResult result = load_usable_channel(slot, &channel, &digital);
    if (result != CHANNEL_READY) {
        return result;
    }
    if (scanning && channel.stock.skip_scan) {
        return CHANNEL_UNSUPPORTED;
    }
    view->vfo.scan = false;
    view->slot = slot;
    view->memory_valid = true;
    view->channel = channel;
    if (view->zone_active && channel_index(channel_list(view), slot) < view->zone.count) {
        view->zone.last[view->side] = (uint16_t)slot;
    }
    view->mode = memory_mode(channel.stock.mode);
    if (radio_is_hf(view->mode)) {
        view->memory_dmr = digital;
        sync_power(view);
        request_dmr_profile(&view->memory_dmr);
    } else {
        view->memory_fm = base_fm_settings();
        load_fm_channel(&view->memory_fm, &channel.stock);
        sync_power(view);
    }
    return CHANNEL_READY;
}

static ChannelResult enter_zone(RadioView *view, unsigned index, unsigned preferred)
{
    ChannelResult result = read_zone(index, &zone_work);
    if (result != CHANNEL_READY) {
        return result;
    }
    unsigned count = 0;
    for (unsigned i = 0; i < zone_work.count; ++i) {
        MemoryChannel channel;
        DmrProfile profile;
        result = load_usable_channel(zone_work.members[i], &channel, &profile);
        if (result == CHANNEL_READY || result == CHANNEL_READ_ERROR) {
            zone_work.members[count++] = zone_work.members[i];
        }
    }
    zone_work.count = count;
    ChannelList list = {zone_work.members, count};
    unsigned last = view->zone.count && index == view->zone_index ? view->zone.last[view->side] :
                                                                  zone_work.last[view->side];
    if (preferred < STOCK_CHANNEL_COUNT) {
        if (channel_index(list, preferred) == count) return CHANNEL_EMPTY;
        last = preferred;
    }
    unsigned saved = channel_index(list, last);
    unsigned start = saved < count ? saved : 0;
    bool read_failed = false;
    for (unsigned offset = 0; offset < count; ++offset) {
        unsigned slot = zone_work.members[(start + offset) % count];
        result = select_channel(view, slot, false);
        if (result == CHANNEL_READY) {
            view->zone = zone_work;
            view->zone_index = index;
            view->zone.last[view->side] = (uint16_t)slot;
            view->zone_active = true;
            view->memory_scan = false;
            return CHANNEL_READY;
        }
        read_failed |= result == CHANNEL_READ_ERROR;
    }
    return read_failed ? CHANNEL_READ_ERROR : CHANNEL_EMPTY;
}

ChannelResult activate_zone(RadioView *view, unsigned index)
{
    return enter_zone(view,index,UINT16_MAX);
}

static void load_working_side(RadioView *view, unsigned side, const Selection *saved_state)
{
    view->side = side;
    view->zone_index = stock_state[0x18u + side];
    read_vfo(&view->vfo, &view->vfo_dmr, side);
    if (saved_state) {
        unsigned slot = saved_state->slot[side], zone = saved_state->zone[side];
        bool loaded = zone != ALL_CHANNELS && slot < STOCK_CHANNEL_COUNT &&
                      enter_zone(view,zone,slot) == CHANNEL_READY;
        if (!loaded && slot < STOCK_CHANNEL_COUNT)
            loaded = select_channel(view,slot,false) == CHANNEL_READY;
        if (saved_state->vfo[side]) {
            view->mode = RADIO_VFO;
            return;
        }
        if (loaded) return;
        /* A CPS edit may have removed the channel. Fall back to the stock selection. */
    }
    uint8_t mode = stock_state[0x14u + side];
    if (mode == 1) {
        unsigned saved = stock_le16(stock_state + 0x1au + 2u * side);
        if (select_channel(view, saved, false) == CHANNEL_READY) {
            return;
        }
    } else if (mode == 2 && activate_zone(view, view->zone_index) == CHANNEL_READY) {
        return;
    }
    view->mode = RADIO_VFO;
}

static bool program_resume(uint32_t address, const uint8_t *data, size_t size)
{
    return flash_present && address >= RESUME_BASE && address < RESUME_END &&
           size == RESUME_BYTES && address % RESUME_BYTES == 0 &&
           board_flash_program_page(flash_id,address,data,size);
}

static bool erase_resume(uint32_t address)
{
    return flash_present && (address == RESUME_BASE || address == RESUME_BASE + NOR_SECTOR_SIZE) &&
           board_flash_erase_sector(flash_id,address);
}

static void capture_side(Selection *state, const RadioView *view)
{
    unsigned i = view->side;
    state->slot[i] = view->memory_valid ? view->slot : UINT16_MAX;
    state->zone[i] = view->zone_active ? view->zone_index : ALL_CHANNELS;
    state->vfo[i] = radio_is_vfo(view->mode);
}

RadioView *restore_selection(RadioView sides[2])
{
    ResumeIo io = {read_stock, program_resume, erase_resume};
    const Selection *saved = resume_open(&resume_log,io) ? &resume_log.saved : NULL;
    last_selection.active = saved ? saved->active : stock_state[1];
    last_selection.lang = saved ? saved->lang : UI_LANG_PREF_AUTO;
    ui_i18n_set_pref((UiLangPref)last_selection.lang);
    for (unsigned i=0; i<2; ++i) {
        load_working_side(&sides[i],i,saved);
        capture_side(&last_selection,&sides[i]);
    }
    return &sides[last_selection.active];
}

bool remember_selection(const RadioView *view)
{
    if (view->memory_scan || view->vfo.scan) return true;
    Selection next = last_selection;
    next.active = view->side;
    next.lang = (uint8_t)ui_i18n_pref();
    capture_side(&next,view);
    if (selection_equal(&next,&last_selection)) return true;
    if (!device_read_battery().tx_allowed) return true; /* Defer until supply recovers. */
    last_selection = next;
    return resume_save(&resume_log,&next);
}

ChannelResult step_memory(RadioView *view, bool next, bool scanning)
{
    ChannelList list = channel_list(view);
    if (!list.count) {
        return CHANNEL_EMPTY;
    }
    unsigned active = channel_index(list, view->slot);
    bool indexed = active < list.count;
    unsigned index = indexed ? active : next ? list.count - 1u : 0;
    unsigned advance = next ? 1u : list.count - 1u;
    for (unsigned step = indexed ? 1u : 0u; step < list.count; ++step) {
        index = (index + advance) % list.count;
        ChannelResult result = select_channel(view, list.slots[index], scanning);
        if (result == CHANNEL_READY || result == CHANNEL_READ_ERROR) {
            return result;
        }
    }
    return CHANNEL_EMPTY;
}

FmSettings *fm_settings(RadioView *view)
{
    return view->mode == RADIO_MEMORY_FM ? &view->memory_fm : &view->vfo;
}

FmPower dmr_power(const RadioView *view)
{
    if (view->mode == RADIO_VFO_DMR) {
        return view->vfo.power;
    }
    if (view->memory_dmr.ultra_low) {
        return FM_POWER_ULTRA_LOW;
    }
    return view->memory_dmr.channel.power ? FM_POWER_HIGH : FM_POWER_LOW;
}

bool append_packet_mode(unsigned offset, const uint8_t entry[4])
{
    uint8_t verify[4];
    uint32_t address = MODES_ADDRESS + offset;
    return primary_settings && offset >= MODES_LOG && offset < MODES_SIZE && offset%4 == 0 &&
           read_stock(address,verify,4) && stock_le32(verify)==UINT32_MAX &&
           board_flash_program_page(flash_id,address,entry,4) &&
           read_stock(address,verify,4) && !memcmp(verify,entry,4);
}

void power_load(uint8_t *scratch)
{
    powers = (PowerStore){0};
    power_writable = primary_settings && read_stock(POWER_ADDRESS, scratch, POWER_SIZE) &&
                     power_decode(&powers, scratch);
}

bool follows_user(const RadioView *view)
{
    return !radio_is_vfo(view->mode) && power_choice(&powers, view->slot) == POWER_FOLLOW;
}

FmPower user_power(void) { return powers.user; }

void sync_power(RadioView *view)
{
    if (radio_is_vfo(view->mode)) return;
    unsigned choice = power_choice(&powers, view->slot);
    FmPower level = choice == POWER_FOLLOW ? powers.user : choice ? (FmPower)(choice - 1u) :
                    view->channel.stock.power ? FM_POWER_HIGH : FM_POWER_LOW;
    if (radio_hf_memory(view->mode)) {
        view->memory_dmr.ultra_low = level == FM_POWER_ULTRA_LOW;
        view->memory_dmr.channel.power = level == FM_POWER_HIGH;
    } else {
        view->memory_fm.power = level;
    }
}

static void apply_power(RadioView *view, bool follow, FmPower level)
{
    power_set(&powers, view->slot, follow, level);
    sync_power(view);
    if (radio_hf_memory(view->mode)) request_dmr_profile(&view->memory_dmr);
}

void cycle_power(RadioView *view)
{
    FmPower level = radio_is_hf(view->mode) ? dmr_power(view) : fm_settings(view)->power;
    level = (level + 1u) % FM_POWER_COUNT;
    if (radio_is_vfo(view->mode)) {
        view->vfo.power = level;
        if (view->mode == RADIO_VFO_DMR) {
            sync_vfo_dmr(view);
        }
    } else {
        apply_power(view, follows_user(view), level);
    }
}

static const char *append_power(unsigned slot, bool follow, FmPower level)
{
    if (!power_writable || level >= FM_POWER_COUNT) return TR(STR_POWER_LOCKED);
    if (powers.next >= POWER_SIZE) return TR(STR_COMPACT_VIA_CPS);
    uint32_t address = POWER_ADDRESS + powers.next;
    uint8_t entry[4], verify[4];
    power_entry(entry, slot, follow, level);
    /* Only append into a verified erased slot. Never erase primary settings on the panel. */
    if (!read_stock(address, verify, 4) || stock_le32(verify) != UINT32_MAX ||
        !board_flash_program_page(flash_id, address, entry, 4) ||
        !read_stock(address, verify, 4) || memcmp(entry, verify, 4)) {
        power_writable = false;
        return TR(STR_SAVE_FAILED);
    }
    powers.next += 4;
    return NULL;
}

const char *save_user_power(RadioView *view, FmPower level)
{
    const char *error = append_power(POWER_USER_ONLY, true, level);
    if (error) return error;
    powers.user = level;
    if (follows_user(view)) {
        sync_power(view);
        if (radio_hf_memory(view->mode)) request_dmr_profile(&view->memory_dmr);
    }
    return NULL;
}

const char *save_power(RadioView *view, bool follow, FmPower level)
{
    if (radio_is_vfo(view->mode) || view->slot >= STOCK_CHANNEL_COUNT)
        return TR(STR_SELECT_CHANNEL);
    const char *error = append_power(view->slot, follow, level);
    if (error) return error;
    view->memory_scan = false;
    apply_power(view, follow, level);
    return NULL;
}

RadioConfig configure_stock(void)
{
    load_stock_settings();
    if (!flash_present) {
        scan_slot = STOCK_CHANNEL_COUNT;
        scan_zone = STOCK_ZONE_COUNT;
    }
    messages_init((SmsIo){read_stock, program_sms_nor, erase_sms_nor});
    vfo_store = (VfoStore){
        .read = read_stock,
        .program = program_vfo_nor,
        .erase = erase_vfo_nor,
        .sector = ui_sector_buffer()
    };
    return (RadioConfig){&fm_calibration, stock_settings, stock_settings_valid};
}

const uint8_t *ui_stock_settings(void)
{
    return stock_settings;
}

const uint8_t *ui_stock_state(void)
{
    return stock_state;
}

const uint8_t *ui_flash_id(void)
{
    return flash_present ? flash_id : NULL;
}

bool index_channels(void)
{
    bool changed = false;
    for (unsigned i = 0; i < 16 && scan_slot < STOCK_CHANNEL_COUNT; ++i) {
        MemoryChannel channel;
        DmrProfile digital;
        ChannelResult result = load_usable_channel(scan_slot, &channel, &digital);
        if (result == CHANNEL_READ_ERROR && ++index_read_failures < 2u) {
            break;
        }
        if (result == CHANNEL_READY) {
            usable_slots[usable_count++] = (uint16_t)scan_slot;
            changed = true;
        }
        index_read_failures = 0;
        ++scan_slot;
    }
    return changed;
}

void reset_channel_index(void)
{
    scan_slot = 0;
    index_read_failures = 0;
    usable_count = 0;
}

bool channels_indexing(void)
{
    return scan_slot < STOCK_CHANNEL_COUNT;
}

bool channel_pending(unsigned slot)
{
    return channels_indexing() && slot >= scan_slot;
}

bool index_zones(void)
{
    bool changed = false;
    for (unsigned i = 0; i < 2 && scan_zone < STOCK_ZONE_COUNT; ++i, ++scan_zone) {
        if (read_zone(scan_zone, &zone_work) == CHANNEL_READY) {
            zone_ids[zone_count++] = (uint8_t)scan_zone;
            changed = true;
        }
    }
    return changed;
}

unsigned indexed_zone_count(void)
{
    return zone_count;
}

unsigned indexed_zone_id(unsigned row)
{
    return zone_ids[row];
}

const char *indexed_zone_name(unsigned row)
{
    return read_zone(indexed_zone_id(row), &zone_work) == CHANNEL_READY ? zone_work.name : NULL;
}

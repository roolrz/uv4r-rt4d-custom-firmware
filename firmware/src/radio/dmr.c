#include "dmr.h"

#include "board.h"
#include "fm.h"

#include <string.h>

static bool radio_id_valid(uint32_t packed)
{
    /* Stock ID editors accept up to 16776415 before packing the decimal digits. */
    if (packed == 0 || packed > 0x16776415u) {
        return false;
    }
    for (; packed; packed >>= 4) {
        if ((packed & 0xfu) > 9u) {
            return false;
        }
    }
    return true;
}

void dmr_id_text(char out[DMR_ID_TEXT_SIZE], uint32_t packed)
{
    if (packed == 0xaaaaaaaau) {
        memcpy(out, "16777215", DMR_ID_TEXT_SIZE);
        return;
    }
    out[DMR_ID_TEXT_SIZE - 1] = '\0';
    for (size_t i = DMR_ID_TEXT_SIZE - 1; i > 0; --i) {
        out[i - 1] = (char)('0' + (packed & 0xfu));
        packed >>= 4;
    }
}

bool dmr_set_target(DmrProfile *profile, uint32_t decimal, bool group)
{
    if (!decimal || decimal > 16776415u) {
        return false;
    }
    uint32_t packed = 0;
    for (unsigned shift = 0; decimal; shift += 4) {
        packed |= (decimal % 10u) << shift;
        decimal /= 10u;
    }
    profile->contact_id = packed;
    profile->contact_type = group ? 2u : 1u;
    return true;
}

static DmrProfileResult read_contact(DmrFlashRead read, unsigned index, DmrContact *contact)
{
    uint8_t record[21];
    if (index >= DMR_CONTACT_COUNT) {
        return DMR_PROFILE_UNSUPPORTED;
    }
    if (!read(0x5e000u + 21u * index, record, sizeof record)) {
        return DMR_PROFILE_READ_ERROR;
    }
    if (record[0] > 2) {
        return DMR_PROFILE_UNSUPPORTED;
    }
    contact->type = (uint8_t)(1u << record[0]);
    contact->id = stock_le32(record + 1);
    unsigned i = 0;
    while (i < sizeof contact->name - 1u && record[5u + i] && record[5u + i] != 0xffu) {
        contact->name[i] = (char)record[5u + i];
        ++i;
    }
    contact->name[i] = '\0';
    return contact->id != 0 && contact->id != UINT32_MAX ? DMR_PROFILE_READY : DMR_PROFILE_UNSUPPORTED;
}

bool dmr_read_contact(DmrFlashRead read, unsigned index, DmrContact *contact)
{
    return read_contact(read, index, contact) == DMR_PROFILE_READY;
}

bool dmr_read_log_peer(DmrFlashRead read, unsigned index, DmrLogPeer *peer)
{
    uint8_t record[32];
    if (index >= DMR_LOG_COUNT || !read(0x126000u + 32u * index, record, sizeof record) ||
        record[0] > 1 || record[1] > 2) {
        return false;
    }
    peer->incoming = record[0] != 0;
    peer->type = (uint8_t)(1u << record[1]);
    /* Group calls retain the talkgroup, private calls retain the other station. */
    peer->id = stock_le32(record + (peer->incoming && peer->type == 1 ? 2u : 6u));
    return radio_id_valid(peer->id) || (peer->type == 4 && peer->id == 0xaaaaaaaau);
}

DmrProfileResult dmr_load(DmrProfile *profile, const StockChannel *channel, const uint8_t *settings,
                          uint8_t submode, DmrFlashRead read)
{
    FmBand rx_band, tx_band;
    if (channel->mode != STOCK_DMR || channel->encryption || channel->transmit_only ||
        !fm_band(channel->rx_10hz, &rx_band)) {
        return DMR_PROFILE_UNSUPPORTED;
    }
    *profile = (DmrProfile){
        .channel = *channel,
        .radio_id = (channel->options & 8u) ? channel->channel_id : stock_le32(settings + 0x180),
        .tx_level = settings[0x188] % 25u,
        .rx_level = settings[0x187] % 25u,
        .setting_4d = settings[0x193] % 17u,
        .setting_55 = 1u + (settings[0x196] & 1u),
        .setting_5d = settings[0x195] & 1u,
        .setting_0c = submode == 1 ? 0 : settings[0x63],
        .mic = {settings[0x185], settings[0x186]},
        .tx_permitted = !channel->receive_only && fm_band(channel->tx_10hz, &tx_band) && rx_band == tx_band &&
                        stock_tx_frequency_allowed(settings, channel->tx_10hz)
    };
    DmrContact contact;
    if (!radio_id_valid(profile->radio_id)) {
        return DMR_PROFILE_UNSUPPORTED;
    }
    DmrProfileResult contact_result = read_contact(read, channel->contact, &contact);
    if (contact_result != DMR_PROFILE_READY) {
        return contact_result;
    }
    profile->contact_type = contact.type;
    profile->contact_id = contact.id;
    if (channel->rx_group) {
        uint8_t record[80];
        if (!read(0xc6000u + 80u * (channel->rx_group - 1u), record, sizeof record)) {
            return DMR_PROFILE_READ_ERROR;
        }
        for (unsigned i = 0; i < DMR_GROUP_SIZE; ++i) {
            contact_result = read_contact(read, stock_le16(record + 16 + i * 2), &contact);
            if (contact_result == DMR_PROFILE_READ_ERROR) {
                return contact_result;
            }
            if (contact_result == DMR_PROFILE_READY && contact.type == 2) {
                profile->groups[profile->group_count++] = contact.id;
            }
        }
    }
    return DMR_PROFILE_READY;
}

static void store_be32(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)(value >> 24);
    bytes[1] = (uint8_t)(value >> 16);
    bytes[2] = (uint8_t)(value >> 8);
    bytes[3] = (uint8_t)value;
}

enum { BIAS_CONFIG_STEP = 13, DMR_ULTRA_LOW_PA_BIAS = 6, BIAS_REPLY_MS = 100 };

static bool set_runtime_bias(Hf6853 *modem, const DmrProfile *profile)
{
    FmBand band;
    if (!fm_band(profile->channel.tx_10hz, &band)) {
        return false;
    }
    /* FM100B V1.2.0.32 0x7D5A8 writes the working PA bias in normal idle mode.
     * The band is selected by 0x82. Selectors 1 and 2 address the UHF and VHF tables
     * if the module is in its calibration mode. The value here needs RF measurement. */
    uint8_t payload[] = {1, band == FM_UHF ? 1u : 2u, 1, 1, DMR_ULTRA_LOW_PA_BIAS};
    return hf6853_command(modem, HF6853_RUNTIME_PA_BIAS, 1, payload, sizeof payload, false);
}

static bool stop_receive(Hf6853 *modem)
{
    uint8_t payload[15];
    memset(payload, 0x0f, sizeof payload);
    return hf6853_command(modem, 0x3e, 1, payload, sizeof payload, true);
}

static bool configure(Hf6853 *modem, const DmrProfile *profile, size_t step)
{
    /* Stock digital channel selection 0x0801ADF6–0x0801AEEA. */
    const StockChannel *channel = &profile->channel;
    switch (step) {
    case 0: return stop_receive(modem);
    case 1: {
        uint8_t payload[20] = {channel->time_slot, channel->color_code, (channel->options >> 2) & 1u};
        store_be32(payload + 3, channel->rx_10hz * 10u);
        store_be32(payload + 7, channel->tx_10hz * 10u);
        payload[11] = profile->contact_type;
        store_be32(payload + 12, profile->contact_type == 4 ? 0xaaaaaaaau : profile->contact_id);
        payload[17] = profile->ultra_low ? 0 : channel->power;
        return hf6853_command(modem, 0x82, 1, payload, sizeof payload, false);
    }
    case 2: {
        uint8_t option = channel->options & 1u;
        return hf6853_command(modem, 0x62, 1, (uint8_t[]){option, option}, 2, false);
    }
    case 3: return hf6853_command(modem, 0x02, 1, &profile->tx_level, 1, false);
    case 4: return hf6853_command(modem, 0x0b, 1, &profile->rx_level, 1, false);
    case 5: return hf6853_command(modem, 0x4d, 1, &profile->setting_4d, 1, false);
    case 6: return hf6853_command(modem, 0x55, 1, &profile->setting_55, 1, false);
    case 7: {
        /* Direct frame at 0x08006E34, with its original zero checksum bytes. */
        uint8_t payload[] = {profile->setting_5d,0x0a,0xff,0xc8,0x01,0x28,0xff,0x14,0x02,0x50,
                             0xff,0x14,0x03,0x50,0xff,0x14,0x04,0x50,0xff,0x14,0x05,0x50};
        return hf6853_command(modem, 0x5d, 1, payload, sizeof payload, true);
    }
    case 8: return hf6853_command(modem, 0x0c, 1, &profile->setting_0c, 1, false);
    case 9: {
        uint8_t payload[] = {profile->mic[0], profile->mic[1], 0, 0};
        return hf6853_command(modem, 0x49, 1, payload, sizeof payload, false);
    }
    case 10: {
        uint32_t id = profile->radio_id;
        uint8_t payload[] = {(uint8_t)id, (uint8_t)(id >> 8), (uint8_t)(id >> 16), (uint8_t)(id >> 24)};
        return hf6853_command(modem, 0x2a, 1, payload, sizeof payload, false);
    }
    case 11: {
        uint8_t payload[1 + 4 * DMR_GROUP_SIZE] = {profile->group_count};
        for (unsigned i = 0; i < profile->group_count; ++i) {
            store_be32(payload + 1 + i * 4, profile->groups[i]);
        }
        return hf6853_command(modem, 0x84, 1, payload, 1u + 4u * profile->group_count, !channel->rx_group);
    }
    case 12: return hf6853_command(modem, 0x81, 1, (uint8_t[]){0, 0}, 2, false);
    case BIAS_CONFIG_STEP: return set_runtime_bias(modem, profile);
    default: return false;
    }
}

static bool ptt_command(Hf6853 *modem, const DmrProfile *profile, bool down)
{
    uint8_t payload[5] = {profile->contact_type};
    store_be32(payload + 1, profile->contact_id);
    return hf6853_command(modem, 0x06, down ? 1 : 0xff, payload, sizeof payload, false);
}

static void fail(DmrRadio *dmr, Hf6853 *modem, uint32_t now)
{
    board_dmr_speaker(false);
    hf6853_recover(modem, now);
    dmr->status = (DmrStatus){.phase = DMR_ERROR};
}

static void deselect(DmrRadio *dmr, Hf6853 *modem, DmrSelection selection, uint32_t now)
{
    board_dmr_speaker(false);
    dmr->status = (DmrStatus){0};
    if (selection == DMR_RESELECT) {
        dmr->status.phase = DMR_RETUNING;
        return;
    }
    /* Stock 0x0801AEF2 sends both raw frames before waiting for 0x42. */
    if (!stop_receive(modem) || !hf6853_command(modem, 0x42, 1, (uint8_t[]){0xff}, 1, true)) {
        fail(dmr, modem, now);
        return;
    }
    dmr->step = 0;
    dmr->started = now;
    dmr->status.phase = DMR_LEAVING;
}

static void unkey(DmrRadio *dmr, Hf6853 *modem, const DmrProfile *profile, uint32_t now)
{
    if (!ptt_command(modem, profile, false)) {
        fail(dmr, modem, now);
        return;
    }
    dmr->started = now;
    dmr->status.phase = DMR_UNKEYING;
}

static bool tx_blocked(const DmrRadio *dmr, const Hf6853 *modem, const DmrProfile *profile,
                       uint32_t now, bool tx_allowed)
{
    uint8_t admit = profile->channel.tx_admit;
    bool receiving = dmr->status.call.state == 0x60;
    bool busy = modem->channel_busy && now - modem->busy_since_ms < 500u;
    return !tx_allowed || !profile->tx_permitted || (admit && receiving) || (admit == 1 && busy);
}

static void key_transmitter(DmrRadio *dmr, Hf6853 *modem, const DmrProfile *profile, uint32_t now)
{
    board_dmr_speaker(false);
    FmBand band;
    if (!fm_band(profile->channel.rx_10hz, &band)) {
        fail(dmr, modem, now);
        return;
    }
    board_tx_band(band == FM_UHF);
    if (!ptt_command(modem, profile, true)) {
        /* The UART can fail after sending part of the PTT frame. */
        fail(dmr, modem, now);
        return;
    }
    dmr->status.call = (Hf6853Call){0};
    modem->receiving_call = false;
    dmr->started = now;
    dmr->tx_started = now;
    dmr->status.phase = DMR_KEYING;
}

void dmr_tick(DmrRadio *dmr, Hf6853 *modem, const DmrProfile *profile, uint32_t now,
              DmrSelection selection, bool ptt, bool tx_allowed)
{
    bool enabled = selection == DMR_SELECTED;
    uint32_t elapsed = now - dmr->started;
    bool event = dmr->call_sequence != modem->call.sequence;
    if (event) {
        dmr->call_sequence = modem->call.sequence;
    }
    uint8_t call_event = event ? modem->call.state : 0;
    bool tx_finished = call_event == 0x62 || call_event == 0x6e;
    if (call_event == 0x6c && ((enabled && dmr->status.phase == DMR_LISTENING) ||
        (dmr->status.phase >= DMR_KEYING && dmr->status.phase <= DMR_UNKEYING))) {
        fail(dmr, modem, now);
        return;
    }
    if (tx_finished && dmr->status.phase >= DMR_KEYING && dmr->status.phase <= DMR_UNKEYING) {
        dmr->status = (DmrStatus){.phase = DMR_LISTENING};
        dmr->ptt_latched = ptt || board_ptt_pressed();
    }
    switch (dmr->status.phase) {
    case DMR_RETUNING:
        if (selection == DMR_OFF) {
            deselect(dmr, modem, selection, now);
            break;
        }
        /* fall through */
    case DMR_IDLE:
        if (!enabled) {
            break;
        }
        dmr->started = now;
        elapsed = 0;
        dmr->config_retried = false;
        dmr->status.phase = DMR_STARTING;
        /* fall through */
    case DMR_STARTING:
        if (!enabled) {
            dmr->status = (DmrStatus){0};
            break;
        }
        if (modem->phase == HF6853_LISTEN && modem->stats.startup_sent) {
            board_dmr_speaker(false);
            if (configure(modem, profile, 0)) {
                dmr->step = 0;
                dmr->started = now;
                dmr->status.phase = DMR_CONFIGURING;
            } else {
                fail(dmr, modem, now);
            }
        } else if (elapsed >= 9000u) {
            fail(dmr, modem, now);
        }
        break;
    case DMR_CONFIGURING: {
        bool settle = dmr->step == 0;
        /* These two original raw templates advance on any response or after 10 ticks. */
        bool optional = dmr->step == 7 || (dmr->step == 11 && !profile->channel.rx_group);
        if (settle ? elapsed < 20u : modem->pending && elapsed < (optional ? 10u : 100u)) {
            break;
        }
        if (!enabled) {
            deselect(dmr, modem, selection, now);
        } else if (!settle && !optional && modem->pending && !dmr->config_retried) {
            /* A lost response can leave the module partly configured. Reboot and replay once. */
            hf6853_recover(modem, now);
            dmr->config_retried = true;
            dmr->started = now;
            dmr->status = (DmrStatus){.phase = DMR_STARTING};
        } else if (!settle && !optional && (modem->pending || modem->reply_status != 0)) {
            fail(dmr, modem, now);
        } else if (++dmr->step == BIAS_CONFIG_STEP + (profile->ultra_low && profile->tx_permitted ? 1u : 0u)) {
            dmr->status.phase = DMR_LISTENING;
            dmr->ptt_latched = ptt || board_ptt_pressed();
            if (modem->receiving_call) {
                dmr->status.call = modem->call;
                dmr->status.call.state = 0x60;
                board_dmr_speaker(true);
            }
        } else {
            if (settle) {
                /* Drop events from the previous channel before sending the new frequencies. */
                modem->receiving_call = false;
                modem->quality_valid = false;
                modem->rx_slot = 0;
                modem->channel_busy = false;
            }
            if (configure(modem, profile, dmr->step)) {
                dmr->started = now;
            } else {
                fail(dmr, modem, now);
            }
        }
        break;
    }
    case DMR_TX_BIAS:
    case DMR_LISTENING:
        if (!enabled) {
            if (dmr->status.phase == DMR_TX_BIAS && modem->pending) {
                if (elapsed >= BIAS_REPLY_MS) {
                    fail(dmr, modem, now);
                }
                break;
            }
            deselect(dmr, modem, selection, now);
            break;
        }
        if (call_event == 0x60 || call_event == 0x6f || call_event == 0x6d) {
            dmr->status.call = modem->call;
            board_dmr_speaker(modem->call.state == 0x60);
            if (call_event == 0x60) {
                dmr->last_quality_query = now - 500u;
            }
        }
        if (dmr->status.phase == DMR_TX_BIAS) {
            if (modem->pending && elapsed < BIAS_REPLY_MS) {
                break;
            }
            if (modem->pending || modem->reply_status != 0) {
                fail(dmr, modem, now);
                break;
            }
            dmr->status.phase = DMR_LISTENING;
            if (ptt && board_ptt_pressed()) {
                dmr->status.ptt_blocked = tx_blocked(dmr, modem, profile, now, tx_allowed);
                if (!dmr->status.ptt_blocked) {
                    key_transmitter(dmr, modem, profile, now);
                }
            }
        } else if (ptt && !dmr->ptt_latched) {
            dmr->ptt_latched = true;
            if (tx_blocked(dmr, modem, profile, now, tx_allowed)) {
                dmr->status.ptt_blocked = true;
            } else if (profile->ultra_low) {
                if (set_runtime_bias(modem, profile)) {
                    dmr->started = now;
                    dmr->status.phase = DMR_TX_BIAS;
                } else {
                    fail(dmr, modem, now);
                }
            } else {
                key_transmitter(dmr, modem, profile, now);
            }
        }
        if (!ptt && !board_ptt_pressed()) {
            dmr->ptt_latched = false;
            dmr->status.ptt_blocked = false;
        }
        if (dmr->status.phase == DMR_LISTENING && modem->receiving_call) {
            if (now - dmr->last_quality_query >= 500u) {
                hf6853_query_quality(modem);
                dmr->last_quality_query = now;
            }
            dmr->status.quality = modem->quality;
            dmr->status.quality_valid = modem->quality_valid;
            dmr->status.rx_slot = modem->rx_slot;
        } else {
            dmr->status.quality_valid = false;
            dmr->status.rx_slot = 0;
        }
        break;
    case DMR_KEYING:
        if (!ptt || !enabled || !tx_allowed || elapsed >= 1000u) {
            unkey(dmr, modem, profile, now);
        } else if (call_event == 0x61) {
            dmr->status.phase = DMR_TX;
        } else if (call_event == 0x6d || call_event == 0x75) {
            unkey(dmr, modem, profile, now);
        }
        break;
    case DMR_TX:
        if (!ptt || !enabled || !tx_allowed ||
            (profile->channel.tx_limit_ms && now - dmr->tx_started >= profile->channel.tx_limit_ms) ||
            call_event == 0x6d || call_event == 0x75) {
            unkey(dmr, modem, profile, now);
        }
        break;
    case DMR_UNKEYING:
        if (elapsed >= 200u) {
            fail(dmr, modem, now);
        }
        break;
    case DMR_LEAVING:
        if (dmr->step == 0 && ((!modem->pending && modem->reply_status == 0) || elapsed >= 20u)) {
            /* Stock waits up to 20 ms for 0x42, then settles for another 20 ms. */
            modem->pending = false;
            dmr->started = now;
            dmr->step = 1;
        } else if (dmr->step == 1 && elapsed >= 20u) {
            dmr->status = (DmrStatus){0};
        }
        break;
    case DMR_ERROR:
        if (!enabled) {
            dmr->status = (DmrStatus){0};
        }
        break;
    }
}

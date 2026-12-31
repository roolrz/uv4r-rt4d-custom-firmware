#include "dmr.h"

#include "board.h"
#include "fm.h"

#include <string.h>

#define DMR_ALL_CALL_ID 0xaaaaaaaau
#define DMR_MAX_ID_BCD  0x16776415u

enum { CALL_PRIVATE = 1, CALL_GROUP = 2, CALL_ALL = 4 };

static bool radio_id_valid(uint32_t packed)
{
    /* Stock ID editors accept up to 16776415 before packing the decimal digits. */
    if (packed == 0 || packed > DMR_MAX_ID_BCD) {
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
    if (packed == DMR_ALL_CALL_ID) {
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
    profile->contact_type = group ? CALL_GROUP : CALL_PRIVATE;
    return true;
}

static DmrProfileResult read_contact(DmrFlashRead read, unsigned index, DmrContact *contact)
{
    uint8_t record[STOCK_CONTACT_SIZE];
    if (index >= DMR_CONTACT_COUNT) {
        return DMR_PROFILE_UNSUPPORTED;
    }
    if (!read(STOCK_CONTACT_BASE + sizeof record * index, record, sizeof record)) {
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
    uint8_t record[STOCK_CALL_LOG_SIZE];
    if (index >= DMR_LOG_COUNT || !read(STOCK_CALL_LOG_BASE + sizeof record * index, record, sizeof record) ||
        record[0] > 1 || record[1] > 2) {
        return false;
    }
    peer->incoming = record[0] != 0;
    peer->type = (uint8_t)(1u << record[1]);
    /* Group calls retain the talkgroup, private calls retain the other station. */
    peer->id = stock_le32(record + (peer->incoming && peer->type == CALL_PRIVATE ? 2u : 6u));
    return radio_id_valid(peer->id) || (peer->type == CALL_ALL && peer->id == DMR_ALL_CALL_ID);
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
        .radio_id = (channel->options & 8u) ? channel->channel_id : stock_le32(settings + STOCK_DMR_RADIO_ID),
        .tx_level = settings[STOCK_DMR_TX_LEVEL] % 25u,
        .rx_level = settings[STOCK_DMR_RX_LEVEL] % 25u,
        .setting_4d = settings[STOCK_DMR_SETTING_4D] % 17u,
        .setting_55 = 1u + (settings[STOCK_DMR_SETTING_55] & 1u),
        .setting_5d = settings[STOCK_DMR_SETTING_5D] & 1u,
        .setting_0c = submode == 1 ? 0 : settings[STOCK_DMR_SETTING_0C],
        .mic = {settings[STOCK_DMR_MIC_0], settings[STOCK_DMR_MIC_1]},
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
        uint8_t record[STOCK_RX_GROUP_SIZE];
        if (!read(STOCK_RX_GROUP_BASE + sizeof record * (channel->rx_group - 1u), record, sizeof record)) {
            return DMR_PROFILE_READ_ERROR;
        }
        for (unsigned i = 0; i < DMR_GROUP_SIZE; ++i) {
            contact_result = read_contact(read, stock_le16(record + 16 + i * 2), &contact);
            if (contact_result == DMR_PROFILE_READ_ERROR) {
                return contact_result;
            }
            if (contact_result == DMR_PROFILE_READY && contact.type == CALL_GROUP) {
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

enum {
    STEP_STOP_RX,
    STEP_CHANNEL,
    STEP_SLOT,
    STEP_TX_LEVEL,
    STEP_RX_LEVEL,
    STEP_SETTING_4D,
    STEP_SETTING_55,
    STEP_SETTING_5D,
    STEP_SETTING_0C,
    STEP_MIC,
    STEP_RADIO_ID,
    STEP_RX_GROUP,
    STEP_CONFIG_81,
    STEP_BIAS,
    STEP_DONE
};

enum {
    /* On the BK4819 path HF scales B8 by 4, then shifts left 6 into
     * REG_36[15:8]. Use the smallest nonzero bias code, not a wattage. */
    DIGITAL_ULTRA_LOW_PA_BIAS = 1,
    BIAS_REPLY_MS = 100,
    BIAS_WAKE_RETRY_MS = 30,
    KEY_WAKE_RETRY_MS = 150,
    KEY_TIMEOUT_MS = 3000,
    UNKEY_TIMEOUT_MS = 1000
};

bool digital_set_bias(Hf6853 *modem, uint32_t tx_10hz)
{
    FmBand band;
    if (!fm_band(tx_10hz, &band)) {
        return false;
    }
    /* FM100B V1.2.0.32 0x7D5A8 writes the working PA bias in normal idle mode.
     * The band is selected by 0x82. Selectors 1 and 2 address the UHF and VHF tables
     * if the module is in its calibration mode. The value here needs RF measurement. */
    uint8_t payload[] = {
        HF_BIAS_SET, band == FM_UHF ? HF_BIAS_UHF : HF_BIAS_VHF,
        HF_BIAS_FIRST_GROUP, HF_BIAS_FIRST_TABLE, DIGITAL_ULTRA_LOW_PA_BIAS
    };
    return hf6853_command(modem, HF6853_RUNTIME_PA_BIAS, HF_REQUEST, payload, sizeof payload, HF_COMPUTE_SUM);
}

bool digital_begin_bias(DmrRadio *radio, Hf6853 *hf, const DmrProfile *profile, uint32_t now)
{
    if (!digital_set_bias(hf, profile->channel.tx_10hz)) return false;
    radio->started = now;
    radio->wake_seen = radio->wake_retried = false;
    radio->status.phase = DMR_TX_BIAS;
    return true;
}

BiasResult digital_poll_bias(DmrRadio *radio, Hf6853 *hf, const DmrProfile *profile,
                             uint32_t now, bool woke)
{
    if (hf->expected_reply != HF6853_RUNTIME_PA_BIAS) return BIAS_FAILED;
    if (!hf->pending) return hf->reply_status == HF_STATUS_OK ? BIAS_READY : BIAS_DENIED;

    uint32_t elapsed = now - radio->started;
    radio->wake_seen |= woke;
    if (radio->wake_seen && !radio->wake_retried && elapsed >= BIAS_WAKE_RETRY_MS) {
        if (!digital_set_bias(hf, profile->channel.tx_10hz)) return BIAS_FAILED;
        radio->started = now;
        radio->wake_retried = true;
    } else if (elapsed >= BIAS_REPLY_MS) {
        ++hf->stats.timeouts;
        return BIAS_FAILED;
    }
    return BIAS_WAITING;
}

/* Stock direct frame at 0x08006E34. Only the first byte varies by profile.
 * The meaning of the following vendor parameters is still unknown. */
static bool send_setting_5d(Hf6853 *modem, uint8_t setting)
{
    const uint8_t payload[] = {
        setting, 0x0a,
        0xff, 0xc8, 0x01, 0x28,
        0xff, 0x14, 0x02, 0x50,
        0xff, 0x14, 0x03, 0x50,
        0xff, 0x14, 0x04, 0x50,
        0xff, 0x14, 0x05, 0x50
    };
    return hf6853_command(modem, HF_CMD_SETTING_5D, HF_REQUEST, payload, sizeof payload, HF_ZERO_SUM);
}

static bool stop_receive(Hf6853 *modem)
{
    uint8_t payload[HF_STOP_RX_SIZE];
    memset(payload, HF_STOP_RX_FILL, sizeof payload);
    return hf6853_command(modem, HF_CMD_STOP_RX, HF_REQUEST, payload, sizeof payload, HF_ZERO_SUM);
}

static bool configure(Hf6853 *modem, const DmrProfile *profile, size_t step)
{
    /* Stock digital channel selection 0x0801ADF6–0x0801AEEA. */
    const StockChannel *channel = &profile->channel;
    switch (step) {
    case STEP_STOP_RX:
        return stop_receive(modem);
    case STEP_CHANNEL: {
        uint8_t payload[HF_CHANNEL_SIZE] = {
            [HF_CHANNEL_SLOT] = channel->time_slot,
            [HF_CHANNEL_COLOR_CODE] = channel->color_code,
            [HF_CHANNEL_OPTION] = (channel->options >> 2) & 1u,
            [HF_CHANNEL_CALL_TYPE] = profile->contact_type,
            [HF_CHANNEL_POWER] = profile->ultra_low ? 0 : channel->power
        };
        store_be32(payload + HF_CHANNEL_RX_HZ, channel->rx_10hz * 10u);
        store_be32(payload + HF_CHANNEL_TX_HZ, channel->tx_10hz * 10u);
        store_be32(payload + HF_CHANNEL_TARGET_ID,
                    profile->contact_type == CALL_ALL ? DMR_ALL_CALL_ID : profile->contact_id);
        return hf6853_command(modem, HF_CMD_CHANNEL, HF_REQUEST, payload, sizeof payload, HF_COMPUTE_SUM);
    }
    case STEP_SLOT: {
        uint8_t option = channel->options & 1u;
        return hf6853_command(modem, HF_CMD_SLOT, HF_REQUEST, (uint8_t[]){option, option}, 2, HF_COMPUTE_SUM);
    }
    case STEP_TX_LEVEL:
        return hf6853_command(modem, HF_CMD_TX_LEVEL, HF_REQUEST, &profile->tx_level, 1, HF_COMPUTE_SUM);
    case STEP_RX_LEVEL:
        return hf6853_command(modem, HF_CMD_RX_LEVEL, HF_REQUEST, &profile->rx_level, 1, HF_COMPUTE_SUM);
    case STEP_SETTING_4D:
        return hf6853_command(modem, HF_CMD_SETTING_4D, HF_REQUEST, &profile->setting_4d, 1, HF_COMPUTE_SUM);
    case STEP_SETTING_55:
        return hf6853_command(modem, HF_CMD_SETTING_55, HF_REQUEST, &profile->setting_55, 1, HF_COMPUTE_SUM);
    case STEP_SETTING_5D:
        return send_setting_5d(modem, profile->setting_5d);
    case STEP_SETTING_0C:
        return hf6853_command(modem, HF_CMD_SETTING_0C, HF_REQUEST, &profile->setting_0c, 1, HF_COMPUTE_SUM);
    case STEP_MIC: {
        uint8_t payload[] = {profile->mic[0], profile->mic[1], 0, 0};
        return hf6853_command(modem, HF_CMD_MIC, HF_REQUEST, payload, sizeof payload, HF_COMPUTE_SUM);
    }
    case STEP_RADIO_ID: {
        /* Only the local radio ID is little endian on the wire. */
        uint32_t id = profile->radio_id;
        uint8_t payload[] = {(uint8_t)id, (uint8_t)(id >> 8), (uint8_t)(id >> 16), (uint8_t)(id >> 24)};
        return hf6853_command(modem, HF_CMD_RADIO_ID, HF_REQUEST, payload, sizeof payload, HF_COMPUTE_SUM);
    }
    case STEP_RX_GROUP: {
        uint8_t payload[1 + 4 * DMR_GROUP_SIZE] = {profile->group_count};
        for (unsigned i = 0; i < profile->group_count; ++i) {
            store_be32(payload + 1 + i * 4, profile->groups[i]);
        }
        return hf6853_command(modem, HF_CMD_RX_GROUP, HF_REQUEST, payload,
                              1u + 4u * profile->group_count,
                              channel->rx_group ? HF_COMPUTE_SUM : HF_ZERO_SUM);
    }
    case STEP_CONFIG_81:
        return hf6853_command(modem, HF_CMD_CONFIG_81, HF_REQUEST, (uint8_t[]){0, 0}, 2, HF_COMPUTE_SUM);
    case STEP_BIAS:
        return digital_set_bias(modem, profile->channel.tx_10hz);
    default: return false;
    }
}

static bool ptt_command(Hf6853 *modem, const DmrProfile *profile, bool down)
{
    uint8_t payload[HF_CALL_REQUEST_SIZE] = {[HF_CALL_TYPE] = profile->contact_type};
    store_be32(payload + HF_CALL_DESTINATION, profile->contact_id);
    return hf6853_command(modem, HF_CMD_CALL, down ? HF_REQUEST : HF_PTT_RELEASE,
                          payload, sizeof payload, HF_COMPUTE_SUM);
}

static void fail(DmrRadio *dmr, Hf6853 *modem, uint32_t now)
{
    board_dmr_speaker(false);
    hf6853_recover(modem, now);
    dmr->status = (DmrStatus){.phase = DMR_ERROR};
}

enum { LEAVE_WAKE, LEAVE_WAIT_ACK, LEAVE_RETRY, LEAVE_SETTLE };
enum { LEAVE_WAKE_MS = 20, LEAVE_ACK_MS = 20, LEAVE_SETTLE_MS = 20 };

static void send_leave(DmrRadio *dmr, Hf6853 *modem, uint32_t now, bool retry)
{
    if (!hf6853_command(modem, HF_CMD_LEAVE_DMR, HF_REQUEST,
                        (uint8_t[]){0xff}, 1, HF_ZERO_SUM)) {
        fail(dmr, modem, now);
        return;
    }
    dmr->step = retry ? LEAVE_RETRY : LEAVE_WAIT_ACK;
    dmr->started = now;
}

static void deselect(DmrRadio *dmr, Hf6853 *modem, DmrSelection selection, uint32_t now)
{
    board_dmr_speaker(false);
    dmr->status = (DmrStatus){0};
    if (selection == DMR_RESELECT) {
        dmr->status.phase = DMR_RETUNING;
        return;
    }
    /* STOP_RX may only wake the sleeping modem. In a VFO trace the
     * wake indication arrived at +3 ms and the +1 ms LEAVE was lost.
     * Use the same STOP_RX guard as channel configuration, even if
     * the sleep notification was missed. */
    dmr->fm_released = false;
    if (!stop_receive(modem)) {
        fail(dmr, modem, now);
        return;
    }
    dmr->step = LEAVE_WAKE;
    dmr->started = now;
    dmr->status.phase = DMR_LEAVING;
}

/* HF6853_LISTEN only means the six startup frames have finished. Even
 * when booting straight into FM, hand the BK4819 back before driving it.
 * DMR_LEAVING owns both the reply timeout and the settling interval. */
bool dmr_prepare_fm(DmrRadio *dmr, Hf6853 *modem, uint32_t now)
{
    if (dmr->status.phase != DMR_IDLE) return false;
    if (modem->phase == HF6853_POWER_OFF) return true;
    if (modem->phase != HF6853_LISTEN) return false;
    if (dmr->fm_released) return true;
    deselect(dmr, modem, DMR_OFF, now);
    return false;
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
    bool receiving = dmr->status.call.state == HF_CALL_RX_START;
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
    dmr->wake_seen = false;
    dmr->wake_retried = false;
    dmr->status.phase = DMR_KEYING;
}

static void sync_receive(DmrRadio *dmr, const Hf6853 *modem, uint32_t now)
{
    bool was_receiving = dmr->status.call.state == HF_CALL_RX_START;
    if (modem->receiving_call) {
        if (!was_receiving || dmr->status.call.sequence != modem->call.sequence) {
            dmr->status.call = modem->call;
            dmr->status.call.state = HF_CALL_RX_START;
            dmr->last_quality_query = now - 500u;
        }
    } else if (was_receiving) {
        dmr->status.call = (Hf6853Call){0};
    }
    if (was_receiving != modem->receiving_call) {
        board_dmr_speaker(modem->receiving_call);
    }
}

void dmr_tick(DmrRadio *dmr, Hf6853 *modem, const DmrProfile *profile, uint32_t now,
              DmrSelection selection, bool ptt, bool tx_allowed)
{
    /* The radio task owns a single HF bus. Never pass a continuous digital selection to
     * the DMR channel or call builders, including during a profile change. */
    if (profile->channel.mode >= STOCK_YSF && dmr->status.phase != DMR_LEAVING &&
        (selection != DMR_OFF || dmr->status.phase != DMR_IDLE)) {
        stream_tick(dmr, modem, profile, now, selection, ptt, tx_allowed);
        return;
    }
    bool enabled = selection == DMR_SELECTED;
    if (enabled || modem->phase != HF6853_LISTEN) {
        dmr->fm_released = false;
    }
    uint32_t elapsed = now - dmr->started;
    Hf6853Events events = modem->events;
    modem->events = (Hf6853Events){0};
    bool tx_active = dmr->status.phase >= DMR_KEYING && dmr->status.phase <= DMR_UNKEYING;
    if (!enabled || (!ptt && !board_ptt_pressed())) {
        dmr->status.repeater_failed = false;
    }
    if (events.repeater_failed && dmr->status.phase == DMR_KEYING) {
        /* Stock 0x0801E04C reloads the channel after a repeater wake-up failure
         * instead of power-cycling HF6853. Hold the UI prompt until PTT release. */
        bool held = enabled && (ptt || board_ptt_pressed());
        deselect(dmr, modem, enabled ? DMR_RESELECT : selection, now);
        dmr->status.repeater_failed = held;
        dmr->ptt_latched = held;
        return;
    }
    if (events.repeater_failed && (tx_active || dmr->status.phase == DMR_TX_BIAS)) {
        /* During TX or a pending bias change, power down before retrying. */
        bool held = enabled && (ptt || board_ptt_pressed());
        board_dmr_speaker(false);
        hf6853_recover(modem, now);
        dmr->status = (DmrStatus){.phase = DMR_IDLE, .repeater_failed = held};
        dmr->ptt_latched = held;
        return;
    }
    if (enabled && dmr->status.phase == DMR_LISTENING && (events.repeater_failed || events.uart_loss)) {
        /* Stock 0x0801E04C reloads the channel after a repeater failure.
         * A UART overrun can also discard the only RX-end notification. */
        deselect(dmr, modem, DMR_RESELECT, now);
        return;
    }
    if (events.tx_finished && tx_active) {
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
            if (configure(modem, profile, STEP_STOP_RX)) {
                dmr->step = STEP_STOP_RX;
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
        bool settle = dmr->step == STEP_STOP_RX;
        /* These two original raw templates advance on any response or after 10 ticks. */
        bool optional = dmr->step == STEP_SETTING_5D ||
                        (dmr->step == STEP_RX_GROUP && !profile->channel.rx_group);
        if (settle ? elapsed < 20u : modem->pending && elapsed < (optional ? 10u : 100u)) {
            break;
        }
        if (!settle && !optional && modem->pending) {
            ++modem->stats.timeouts;
        }
        if (!enabled) {
            deselect(dmr, modem, selection, now);
        } else if (!settle && !optional && modem->pending && !dmr->config_retried) {
            /* A lost response can leave the module partly configured. Reboot and replay once. */
            bool failed = dmr->status.repeater_failed;
            hf6853_recover(modem, now);
            dmr->config_retried = true;
            dmr->started = now;
            dmr->status = (DmrStatus){.phase = DMR_STARTING, .repeater_failed = failed};
        } else if (!settle && !optional && (modem->pending || modem->reply_status != HF_STATUS_OK)) {
            fail(dmr, modem, now);
        } else if (++dmr->step == (profile->ultra_low && profile->tx_permitted ? STEP_DONE : STEP_BIAS)) {
            dmr->status.phase = DMR_LISTENING;
            dmr->ptt_latched = ptt || board_ptt_pressed();
            sync_receive(dmr, modem, now);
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
        sync_receive(dmr, modem, now);
        if (dmr->status.phase == DMR_TX_BIAS) {
            BiasResult bias = digital_poll_bias(dmr, modem, profile, now, events.woke);
            if (bias == BIAS_WAITING) break;
            if (bias != BIAS_READY) {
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
                if (!digital_begin_bias(dmr, modem, profile, now)) {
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
        if (events.woke) {
            dmr->wake_seen = true;
        }
        if (!ptt || !enabled || !tx_allowed || events.abort_tx || elapsed >= KEY_TIMEOUT_MS) {
            unkey(dmr, modem, profile, now);
        } else if (events.tx_started) {
            dmr->status.phase = DMR_TX;
        } else if (dmr->wake_seen && !dmr->wake_retried && elapsed >= KEY_WAKE_RETRY_MS) {
            if (!ptt_command(modem, profile, true)) {
                fail(dmr, modem, now);
            } else {
                dmr->started = now;
                dmr->wake_retried = true;
            }
        }
        break;
    case DMR_TX:
        if (!ptt || !enabled || !tx_allowed ||
            (profile->channel.tx_limit_ms && now - dmr->tx_started >= profile->channel.tx_limit_ms) ||
            events.abort_tx) {
            unkey(dmr, modem, profile, now);
        }
        break;
    case DMR_UNKEYING:
        if (elapsed >= UNKEY_TIMEOUT_MS) {
            ++modem->stats.timeouts;
            fail(dmr, modem, now);
        }
        break;
    case DMR_LEAVING:
        if (dmr->step == LEAVE_WAKE) {
            if (elapsed >= LEAVE_WAKE_MS) send_leave(dmr, modem, now, false);
        } else if (dmr->step == LEAVE_SETTLE) {
            if (elapsed >= LEAVE_SETTLE_MS) {
                dmr->fm_released = modem->phase == HF6853_LISTEN;
                dmr->status = (DmrStatus){0};
            }
        } else if (!modem->pending && modem->expected_reply == HF_CMD_LEAVE_DMR &&
                   modem->reply_status == HF_STATUS_OK) {
            dmr->step = LEAVE_SETTLE;
            dmr->started = now;
        } else if (!modem->pending || elapsed >= LEAVE_ACK_MS) {
            if (modem->pending) ++modem->stats.timeouts;
            if (dmr->step == LEAVE_WAIT_ACK) {
                send_leave(dmr, modem, now, true);
            } else {
                /* No confirmed handoff. Use the existing powered-off FM
                 * path before allowing the MCU to drive the BK4819 bus. */
                fail(dmr, modem, now);
            }
        }
        break;
    case DMR_ERROR:
        if (!enabled) {
            dmr->status = (DmrStatus){0};
        }
        break;
    }
}

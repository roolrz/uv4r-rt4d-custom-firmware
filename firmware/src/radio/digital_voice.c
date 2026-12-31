#include "dmr.h"
#include "board.h"
#include "fm.h"

#include <string.h>

/* Continuous digital voice. Share the RF handoff, power, PTT and watchdog.
 * Only YSF has a legacy configuration and legacy keepalive opcode. */
_Static_assert(YSF_CALL_LENGTH == HF_YSF_CALL_SIZE, "YSF callsign size");
enum { CONFIG_MS = 500, PTT_MS = 400, RX_HANG_MS = 450, START_MS = 9000,
       LEGACY_TX_MS = 10000, KEEPALIVE_MS = 1000 };

/* Use a stable local base-36 station ID across channels and callsign edits.
 * Only the five printable characters go to HF. Never send the UID itself. */
static bool radio_id(uint8_t out[HF_YSF_RADIO_ID_SIZE])
{
    uint32_t uid[3];
    if (!board_device_uid(uid)) return false;
    uint32_t value = 2166136261u;
    for (unsigned i = 0; i < sizeof uid; ++i)
        value = (value ^ ((const uint8_t *)uid)[i]) * 16777619u;
    for (unsigned i = HF_YSF_RADIO_ID_SIZE; i; --i) {
        out[i - 1] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"[value % 36u];
        value /= 36u;
    }
    return true;
}

/* Older HF images only understand a single frequency and low power.
 * Never silently transmit on the repeater output with those images. */
static uint32_t timeout_ms(const Hf6853 *hf, const StockChannel *ch)
{
    uint32_t limit = ch->tx_limit_ms;
    return !hf->ysf_channel_tx && (!limit || limit > LEGACY_TX_MS) ? LEGACY_TX_MS : limit;
}

static bool tx_permitted(const Hf6853 *hf, const DmrProfile *profile)
{
    const StockChannel *ch = &profile->channel;
    FmBand rx, tx;
    if (!hf->ysf_tx_capable || !profile->tx_permitted || ch->receive_only ||
        (ch->mode == STOCK_YSF && !ch->ysf.call[0]) ||
        !fm_band(ch->rx_10hz, &rx) || !fm_band(ch->tx_10hz, &tx) || rx != tx) return false;
    return hf->ysf_channel_tx || (ch->rx_10hz == ch->tx_10hz &&
                                 (profile->ultra_low || ch->power == FM_POWER_LOW));
}

/* YSF4 alone does not advertise the experimental modes. Match all four
 * binary version bytes, including the build number, before sending any AT. */
static uint8_t stream_base(const Hf6853 *hf, StockMode mode)
{
    if (mode == STOCK_YSF) return hf->ysf_capable ? HF_CMD_YSF_CONFIG : 0;
    const uint8_t *v = hf->stats.version;
    if (!hf->ysf_channel_tx || !hf->stats.version_received) return 0;
    bool multi = hf6853_multimode(&hf->stats);
    if (!multi && (v[0] != 2 || v[1] != 0 || v[2] != 1)) return 0;
    bool combined = multi || v[3] == 14 || v[3] == 15 || v[3] == 16;
    switch (mode) {
    case STOCK_NXDN: return (v[3] == 11 || combined) ? HF_CMD_NXDN_CONFIG : 0;
    case STOCK_P25: return (v[3] == 11 || combined) ? HF_CMD_P25_CONFIG : 0;
    case STOCK_DSTAR: return (v[3] == 12 || combined) ? HF_CMD_DSTAR_CONFIG : 0;
    case STOCK_M17: return (v[3] == 13 || combined) ? HF_CMD_M17_CONFIG : 0;
    default: return 0;
    }
}

static void big_endian(uint8_t *p, uint32_t value, unsigned size)
{
    while (size) {
        p[--size] = (uint8_t)value;
        value >>= 8;
    }
}

static unsigned dv_config(uint8_t *p, const Hf6853 *hf, const DmrProfile *profile)
{
    const StockChannel *ch = &profile->channel;
    const DvSettings *dv = &ch->dv;
    big_endian(p + 2, ch->rx_10hz, 4);
    big_endian(p + 6, ch->tx_10hz, 4);
    p[10] = profile->ultra_low ? FM_POWER_LOW : ch->power;
    p[11] = tx_permitted(hf, profile);
    big_endian(p + 12, ch->tx_limit_ms / 1000u, 2);
    if (ch->mode == STOCK_NXDN || ch->mode == STOCK_P25) {
        big_endian(p + 14, dv->access, 2);
        big_endian(p + 16, dv->source, 3);
        big_endian(p + 19, dv->target, 2);
        p[21] = dv->individual;
        return 22;
    }
    unsigned width = 8;
    if (ch->mode == STOCK_M17) {
        width = 9;
        p[10] |= p[11] << 1;
        p[11] = (uint8_t)dv->access;
    }
    for (unsigned i = 0; i < width; i++) {
        p[14 + i] = dv->my[i] ? dv->my[i] : ' ';
        p[14 + width + i] = dv->ur[i] ? dv->ur[i] : ' ';
    }
    return 14 + 2 * width;
}

static bool command(Hf6853 *hf, const DmrProfile *profile, uint8_t op)
{
    if (!hf->ysf_capable) return false;
    uint8_t bytes[32] = {hf->stream_generation >> 8, (uint8_t)hf->stream_generation};
    unsigned length = HF_YSF_TOKEN_SIZE;
    if (profile->channel.mode != STOCK_YSF) {
        if (op == hf->stream_config) length = dv_config(bytes, hf, profile);
    } else if (op == HF_CMD_YSF_CONFIG) {
        const StockChannel *ch = &profile->channel;
        if (ch->ysf.rx_dg > YSF_DG_MAX || ch->ysf.tx_dg > YSF_DG_MAX)
            return false;
        for (unsigned i = 0; i < 4; ++i) bytes[HF_YSF_FREQUENCY + i] = (uint8_t)(ch->rx_10hz >> (8u * i));
        bytes[HF_YSF_RX_DG] = ch->ysf.rx_dg;
        bytes[HF_YSF_TX_DG] = ch->ysf.tx_dg;
        bytes[HF_YSF_TX_ALLOWED] = tx_permitted(hf, profile);
        bytes[HF_YSF_POWER] = profile->ultra_low ? FM_POWER_LOW : ch->power;
        uint32_t seconds = timeout_ms(hf, ch) / 1000u;
        bytes[HF_YSF_TIMEOUT_LO] = (uint8_t)seconds;
        bytes[HF_YSF_TIMEOUT_HI] = (uint8_t)(seconds >> 8);
        for (unsigned i = 0; i < YSF_CALL_LENGTH; ++i)
            bytes[HF_YSF_CALLSIGN + i] = ch->ysf.call[i] ? (uint8_t)ch->ysf.call[i] : ' ';
        length = HF_YSF_CONFIG_SIZE;
        if (hf->ysf_radio_id && bytes[HF_YSF_TX_ALLOWED]) {
            if (!radio_id(bytes + HF_YSF_RADIO_ID)) {
                bytes[HF_YSF_TX_ALLOWED] = 0;
            } else if (hf->ysf_channel_tx) {
                for (unsigned i = 0; i < 4; ++i)
                    bytes[HF_YSF_TX_FREQUENCY+i] = (uint8_t)(ch->tx_10hz >> (8u*i));
                length = HF_YSF_CHANNEL_CONFIG;
            } else length = HF_YSF_CONFIG_WITH_ID;
        }
    }
    return hf6853_command(hf, op, HF_REQUEST, bytes, length, HF_COMPUTE_SUM);
}

static void stop(DmrRadio *radio, Hf6853 *hf, uint32_t now, DmrPhase next)
{
    board_dmr_speaker(false);
    hf6853_recover(hf, now);
    *radio = (DmrRadio){.status.phase = next};
}

void stream_tick(DmrRadio *radio, Hf6853 *hf, const DmrProfile *profile, uint32_t now, DmrSelection selection,
                 bool ptt, bool tx_allowed)
{
    const StockChannel *ch = &profile->channel;
    DmrStatus *s = &radio->status;
    uint8_t base = stream_base(hf, ch->mode);
    uint8_t key = base + HF_DV_KEY, release = base + HF_DV_RELEASE;
    uint8_t keepalive = ch->mode == STOCK_YSF ? HF_CMD_YSF_KEEPALIVE : (unsigned)base + HF_DV_KEEPALIVE;
    bool lost = hf->events.uart_loss;
    bool woke = hf->events.woke;
    hf->events = (Hf6853Events){0};
    if (selection != DMR_SELECTED) {
        /* No DMR leave or analog bus takeover on an active digital voice session. */
        stop(radio, hf, now, DMR_IDLE);
        return;
    }
    if (s->phase == DMR_ERROR) return;
    if (s->phase == DMR_IDLE || s->phase == DMR_RETUNING) {
        board_dmr_speaker(false);
        if (s->phase == DMR_RETUNING || radio->fm_released) hf6853_recover(hf, now);
        *radio = (DmrRadio){.status.phase = DMR_STARTING, .started = now};
    }
    uint32_t elapsed = now - radio->started;
    if (s->phase == DMR_STARTING) {
        if (hf->phase != HF6853_LISTEN || !hf->stats.startup_sent) {
            if (elapsed >= START_MS) stop(radio, hf, now, DMR_ERROR);
            return;
        }
        if (!base) {
            s->phase = DMR_ERROR;
            s->stream_unavailable = true;
            return;
        }
        hf->stream_config = base;
        ++hf->stream_generation;
        hf->stream_source[0] = 0;
        if (!command(hf, profile, base)) {
            stop(radio, hf, now, DMR_ERROR);
            return;
        }
        s->phase = DMR_CONFIGURING;
        radio->started = now;
        return;
    }
    if (lost || !base || hf->stream_config != base || hf->phase != HF6853_LISTEN) {
        stop(radio, hf, now, DMR_ERROR);
        return;
    }
    s->stream_rx_only = !hf->ysf_tx_capable;
    bool allowed = tx_allowed && tx_permitted(hf, profile);
    /* A matching denial guarantees that the PA was never enabled. Process
     * it before an early PTT release can overwrite the outstanding reply. */
    if (s->phase == DMR_KEYING && !hf->pending && hf->expected_reply == key &&
        hf->reply_status == HF_YSF_KEY_DENIED) {
        s->phase = DMR_LISTENING;
        s->ptt_blocked = radio->ptt_latched = ptt || board_ptt_pressed();
    }
    uint32_t limit = timeout_ms(hf, ch);
    if ((s->phase == DMR_KEYING || s->phase == DMR_TX) &&
        (!ptt || !allowed || (limit && now - radio->tx_started >= limit))) {
        /* Release always takes priority over an outstanding keepalive. */
        if (!command(hf, profile, release)) {
            stop(radio, hf, now, DMR_ERROR);
            return;
        }
        radio->started = now;
        s->phase = DMR_UNKEYING;
        return;
    }
    if (s->phase == DMR_TX && hf->ysf_channel_tx) {
        /* Only an acknowledged KEY enters here. Never refresh tx_started. */
        if (hf->pending && elapsed < PTT_MS) return;
        if (hf->pending || hf->reply_status != HF_STATUS_OK) {
            if (hf->pending) ++hf->stats.timeouts;
            stop(radio, hf, now, DMR_ERROR);
        } else if (elapsed >= KEEPALIVE_MS) {
            if (!command(hf, profile, keepalive))
                stop(radio, hf, now, DMR_ERROR);
            else
                radio->started = now;
        }
        return;
    }
    if (s->phase == DMR_CONFIGURING || s->phase == DMR_KEYING || s->phase == DMR_UNKEYING) {
        /* P25 can finish a partial 180 ms LDU and send a terminator. */
        unsigned deadline = s->phase == DMR_CONFIGURING                           ? CONFIG_MS
                            : (ch->mode != STOCK_YSF && s->phase == DMR_UNKEYING) ? 800u
                                                                                  : PTT_MS;
        if (hf->pending && elapsed < deadline) return;
        uint8_t expected = s->phase == DMR_CONFIGURING ? base : s->phase == DMR_KEYING ? key : release;
        if (hf->pending || hf->expected_reply != expected || hf->reply_status != HF_STATUS_OK) {
            if (hf->pending) ++hf->stats.timeouts;
            stop(radio, hf, now, DMR_ERROR);
            return;
        }
        if (s->phase == DMR_CONFIGURING && profile->ultra_low && tx_permitted(hf, profile)) {
            radio->stream_key_after_bias = false;
            if (!digital_begin_bias(radio, hf, profile, now)) stop(radio, hf, now, DMR_ERROR);
            return;
        }
        s->phase = s->phase == DMR_KEYING ? DMR_TX : DMR_LISTENING;
        radio->ptt_latched = ptt || board_ptt_pressed();
    }
    if (s->phase != DMR_LISTENING && s->phase != DMR_TX_BIAS) return;
    /* M17 reports once on open and once on close. Other modes refresh on voice. */
    bool rx = hf->stream_source[0] && (ch->mode == STOCK_M17 || now - hf->stream_rx_ms < RX_HANG_MS) &&
              (ch->mode != STOCK_YSF || !ch->ysf.rx_dg || ch->ysf.rx_dg == hf->ysf_dg);
    if (rx != (s->call.state == HF_CALL_RX_START)) board_dmr_speaker(rx);
    s->call.state = rx ? HF_CALL_RX_START : HF_CALL_RX_END;
    if (rx) memcpy(s->stream_source, hf->stream_source, sizeof s->stream_source);
    bool bias_ready = false;
    if (s->phase == DMR_TX_BIAS) {
        /* Never let a tune ACK, a late ACK after release, or a new incoming
         * call start a transmission. Finish draining the pending reply. */
        if (!ptt || !board_ptt_pressed() || !allowed || rx) radio->stream_key_after_bias = false;
        BiasResult bias = digital_poll_bias(radio, hf, profile, now, woke);
        if (bias == BIAS_WAITING) return;
        if (bias == BIAS_FAILED) {
            stop(radio, hf, now, DMR_ERROR);
            return;
        }
        s->phase = DMR_LISTENING;
        radio->ptt_latched = ptt || board_ptt_pressed();
        if (!radio->stream_key_after_bias) return;
        if (bias == BIAS_DENIED) {
            s->ptt_blocked = true;
            return;
        }
        bias_ready = true;
    }
    if (!ptt && !board_ptt_pressed()) {
        radio->ptt_latched = false;
        s->ptt_blocked = false;
    } else if (ptt && (!radio->ptt_latched || bias_ready)) {
        radio->ptt_latched = true;
        FmBand band;
        if (rx || !allowed || !fm_band(ch->tx_10hz, &band)) {
            s->ptt_blocked = true;
            return;
        }
        if (profile->ultra_low && !bias_ready) {
            radio->stream_key_after_bias = true;
            if (!digital_begin_bias(radio, hf, profile, now)) stop(radio, hf, now, DMR_ERROR);
            return;
        }
        board_tx_band(band == FM_UHF);
        if (!command(hf, profile, key)) {
            stop(radio, hf, now, DMR_ERROR);
            return;
        }
        radio->started = radio->tx_started = now;
        s->phase = DMR_KEYING;
    }
}

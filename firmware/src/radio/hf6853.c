#include "hf6853.h"

#include <string.h>

enum {
    RX_GAP_MS = 50, READY_TIMEOUT_MS = 3000,
    POWER_OFF_MS = 1000, BOOT_REPLY_MS = 100
};

/* Normal boot at 0x08007F60 in UV-4R V3.16. The payloads are opaque. */
static const struct {
    uint8_t command;
    uint8_t length;
    uint8_t payload[2];
} boot_commands[] = {
    {HF_CMD_VERSION, 1, {0x01}},
    {HF_CMD_BOOT_57, 2, {0x00, 0x00}},
    {HF_CMD_BOOT_45, 1, {0x02}},
    {HF_CMD_BOOT_48, 1, {0x0F}},
    {HF_CMD_MIC, 2, {0x01, 0x00}},
    {HF_CMD_BOOT_4C, 1, {0x01}},
};

/* The stock checksum routine at 0x08002EA8 substitutes FF FF at offset 4. */
static uint16_t checksum(const uint8_t *bytes, size_t count)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < count; ++i) {
        uint32_t byte = i == HF_SUM_HIGH || i == HF_SUM_LOW ? 0xffu : bytes[i];
        sum += (i & 1u) ? byte : byte << 8;
    }
    while (sum >> 16) {
        sum = (sum & 0xffffu) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

size_t hf6853_make_frame(uint8_t *out, size_t capacity, uint8_t command, uint8_t direction,
                         uint8_t status, const uint8_t *payload, size_t length)
{
    if (out == NULL || length > HF6853_MAX_PAYLOAD ||
        capacity < HF6853_FRAME_OVERHEAD + length || (length && payload == NULL)) {
        return 0;
    }
    out[HF_START] = HF6853_SOF;
    out[HF_COMMAND] = command;
    out[HF_DIRECTION] = direction;
    out[HF_STATUS] = status;
    out[HF_LENGTH_HIGH] = (uint8_t)(length >> 8);
    out[HF_LENGTH_LOW] = (uint8_t)length;
    if (length) {
        memcpy(out + HF6853_HEADER_SIZE, payload, length);
    }
    out[HF6853_HEADER_SIZE + length] = HF6853_EOF;
    size_t total = HF6853_FRAME_OVERHEAD + length;
    uint16_t sum = checksum(out, total);
    out[HF_SUM_HIGH] = (uint8_t)(sum >> 8);
    out[HF_SUM_LOW] = (uint8_t)sum;
    return total;
}

void hf6853_start(Hf6853 *modem, Hf6853Io io, uint32_t now_ms)
{
    memset(modem, 0, sizeof *modem);
    modem->io = io;
    modem->phase = HF6853_WAIT_READY;
    modem->phase_start_ms = now_ms;
    io.power(true);
}

static uint32_t big32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3];
}

static void report_call(Hf6853 *modem, uint8_t event)
{
    switch (event) {
    case HF_CALL_RX_START:
        modem->receiving_call = true;
        modem->quality_valid = false;
        break;
    case HF_CALL_REPEATER_FAILED:
        modem->events.repeater_failed = true;
        /* fall through */
    case HF_CALL_RESET:
        modem->events.abort_tx = true;
        /* fall through */
    case HF_CALL_RX_END:
        modem->receiving_call = false;
        modem->quality_valid = false;
        modem->rx_slot = 0;
        break;
    case HF_CALL_TX_START:
        modem->events.tx_started = true;
        break;
    case HF_CALL_TX_END:
    case HF_CALL_TX_END_ALT:
        modem->events.tx_finished = true;
        break;
    case HF_CALL_REPEATER_WAKING:
        /* Repeater CSBK wake-up is in progress; keep keying until 0x61 or 0x6C. */
        break;
    default:
        return;
    }
    modem->call.state = event;
    ++modem->call.sequence;
}

static void handle_notification(Hf6853 *modem, uint8_t command, uint8_t status,
                                const uint8_t *payload, size_t length, uint32_t now_ms)
{
    switch (command) {
    case HF_CMD_QUALITY:
        if (status == HF_STATUS_OK && length && modem->receiving_call) {
            modem->quality = payload[0];
            modem->quality_valid = true;
        }
        break;
    case HF_CMD_SLOT:
        if (length == HF_SLOT_REPORT_SIZE && !modem->rx_slot) {
            uint8_t slot = payload[HF_SLOT_REPORT_SIZE - 1] & HF_SLOT_MASK;
            if (slot == 1u || slot == 2u) {
                modem->rx_slot = slot;
            }
        }
        break;
    case HF_CMD_CALL:
        if (status == HF_CALL_RX_START) {
            if (length < HF_CALL_RX_MIN_SIZE) {
                return;
            }
            modem->call.type = payload[HF_CALL_TYPE];
            modem->call.source = big32(payload + HF_CALL_SOURCE);
            modem->call.destination = big32(payload + HF_CALL_DESTINATION);
        }
        report_call(modem, status);
        break;
    case HF_CMD_CHANNEL_ACTIVITY:
        if (!length) {
            return;
        }
        if (payload[0] == 0) {
            modem->channel_busy = false;
            modem->rx_slot = 0;
        } else if (payload[0] == 1) {
            /* Stock 0x08006A34 treats activity during a call as end of RX. */
            if (modem->receiving_call) {
                report_call(modem, HF_CALL_RX_END);
            } else {
                modem->channel_busy = true;
                modem->busy_since_ms = now_ms;
            }
        }
        break;
    case HF_CMD_RX_STATE:
        if (length && payload[0] == HF_RX_STATE_ENDED && modem->receiving_call) {
            report_call(modem, HF_CALL_RX_END);
        }
        break;
    }
}

static void stream_report(Hf6853 *hf, uint8_t status, const uint8_t *p, size_t n, uint32_t now)
{
    if (status == HF_CALL_RX_END && n == 2) {
        hf->stream_source[0] = 0;
        return;
    }
    if (hf->stream_config == HF_CMD_DSTAR_CONFIG && status == 0x61 && n == 5) {
        hf->stream_rx_ms = now; /* Slow data accompanies each voice word. */
        return;
    }
    if (status != HF_CALL_RX_START) return;
    char source[HF_YSF_CALL_SIZE + 1] = {0};
    if (hf->stream_config == HF_CMD_DSTAR_CONFIG && n == 43) {
        /* MY starts 27 bytes into the validated DV header. */
        for (unsigned i = 0; i < 8 && p[29 + i] != ' '; i++) {
            if (p[29 + i] < 33 || p[29 + i] > 126) return;
            source[i] = p[29 + i];
        }
    } else if (hf->stream_config == HF_CMD_M17_CONFIG && n == 32) {
        static const char digits[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-/.";
        uint64_t id = 0;
        for (unsigned i = 8; i < 14; i++) id = (id << 8) | p[i];
        for (unsigned i = 0; i < 9 && id; i++, id /= 40) source[i] = digits[id % 40];
        if (id) return;
    } else if ((hf->stream_config == HF_CMD_NXDN_CONFIG || hf->stream_config == HF_CMD_P25_CONFIG) &&
               n == 10) {
        unsigned id = ((unsigned)p[4] << 16) | ((unsigned)p[5] << 8) | p[6];
        unsigned digits = 0;
        for (unsigned v = id; v; v /= 10) ++digits;
        while (digits) {
            source[--digits] = '0' + id % 10;
            id /= 10;
        }
    } else
        return;
    /* P25 HDU opens audio before LDU1 supplies the caller ID. */
    if (!source[0]) memcpy(source, "RX", 3);
    memcpy(hf->stream_source, source, sizeof source);
    hf->stream_rx_ms = now;
}

static void accept_frame(Hf6853 *modem, size_t length, uint32_t now_ms)
{
    const uint8_t *frame = modem->rx;
    uint8_t command = frame[HF_COMMAND];
    uint8_t status = frame[HF_STATUS];
    ++modem->stats.valid_frames;
    if (modem->on_frame) {
        modem->on_frame(frame, HF6853_FRAME_OVERHEAD + length);
    }
    if (command == HF_CMD_READY) {
        modem->ready = status == HF_STATUS_OK;
    }
    if (modem->phase == HF6853_WAIT_REPLY && command == boot_commands[modem->boot_step].command) {
        modem->reply_received = status != HF_STATUS_UNSET;
    }
    if (command == HF_CMD_VERSION && status == HF_STATUS_OK && length >= sizeof modem->stats.version) {
        memcpy(modem->stats.version, frame + HF6853_HEADER_SIZE, sizeof modem->stats.version);
        modem->stats.version_received = true;
        ++modem->stats.version_replies;
        const uint8_t *suffix = frame + HF6853_HEADER_SIZE + 4;
        bool extension = frame[HF_DIRECTION] == HF_DIRECTION_MODULE && length == 8;
        modem->ysf_channel_tx = extension && !memcmp(suffix, "YSF4", 4);
        modem->ysf_radio_id = modem->ysf_channel_tx || (extension && !memcmp(suffix, "YSF3", 4));
        modem->ysf_tx_capable = modem->ysf_radio_id || (extension && !memcmp(suffix, "YSF2", 4));
        modem->ysf_capable = modem->ysf_tx_capable || (extension && !memcmp(suffix, "YSF1", 4));
    }
    if (modem->phase != HF6853_LISTEN) {
        return;
    }
    uint8_t base = modem->stream_config;
    if (base && base != HF_CMD_YSF_CONFIG && command >= base && command <= base+HF_DV_REPORT) {
        const uint8_t *p = frame + HF6853_HEADER_SIZE;
        if (frame[HF_DIRECTION] != HF_DIRECTION_MODULE || length < 2 ||
            p[0] != (modem->stream_generation >> 8) || p[1] != (uint8_t)modem->stream_generation) return;
        if (command == base+HF_DV_REPORT) {
            stream_report(modem, status, p, length, now_ms);
            return;
        }
        if (length != 2) return;
    }
    if ((command >= HF_CMD_YSF_CONFIG && command <= HF_CMD_YSF_RX) || command == HF_CMD_YSF_KEEPALIVE) {
        const uint8_t *payload = frame + HF6853_HEADER_SIZE;
        if ((base && base != HF_CMD_YSF_CONFIG) || !modem->ysf_capable || frame[HF_DIRECTION] != HF_DIRECTION_MODULE ||
            length < HF_YSF_TOKEN_SIZE || payload[0] != (modem->stream_generation >> 8) ||
            payload[1] != (uint8_t)modem->stream_generation) return;
        if (command == HF_CMD_YSF_RX) {
            if (status == HF_CALL_RX_END && length == HF_YSF_TOKEN_SIZE) {
                modem->stream_source[0] = 0;
            } else if (status == HF_CALL_RX_START && length == 3 + HF_YSF_CALL_SIZE && payload[2] <= 99) {
                unsigned n = 0;
                for (unsigned i = 0; i < HF_YSF_CALL_SIZE; ++i) {
                    uint8_t c = payload[i + 3];
                    if (c == ' ') continue;
                    if (n != i || !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '-')) return;
                    ++n;
                }
                memcpy(modem->stream_source, payload + 3, n);
                modem->stream_source[n] = 0;
                modem->ysf_dg = payload[2];
                modem->stream_rx_ms = now_ms;
            }
            return;
        }
        if (length != HF_YSF_TOKEN_SIZE) return;
    }
    if (command == HF_CMD_STOP_RX && length == 0 && status == HF_STATUS_OK) {
        if (frame[HF_DIRECTION] == HF_DIR_SLEEP) {
            modem->asleep = true;
        } else if (frame[HF_DIRECTION] == HF_DIR_WAKE) {
            modem->asleep = false;
            modem->events.woke = true;
        }
    }

    /* FM100B 0x3557c uses the empty ACK builder for slot configuration.
     * Its ten-byte slot report can arrive while that ACK is outstanding. */
    bool command_reply = command != HF_CMD_SLOT || length != HF_SLOT_REPORT_SIZE;
    if (command == HF6853_RUNTIME_PA_BIAS) {
        command_reply = frame[HF_DIRECTION] == HF_DIRECTION_MODULE && length == 0;
    }
    if (modem->pending && command == modem->expected_reply && status != HF_STATUS_UNSET && command_reply) {
        modem->reply_status = status;
        modem->pending = false;
    }
    handle_notification(modem, command, status, frame + HF6853_HEADER_SIZE, length, now_ms);
}

bool hf6853_command(Hf6853 *modem, uint8_t command, uint8_t status, const uint8_t *payload,
                    size_t length, HfChecksumMode checksum_mode)
{
    uint8_t frame[HF6853_FRAME_OVERHEAD + HF6853_MAX_COMMAND_PAYLOAD];
    if (modem->phase != HF6853_LISTEN) {
        return false;
    }
    size_t count = hf6853_make_frame(frame, sizeof frame, command, HF_DIRECTION_HOST, status, payload, length);
    if (count == 0) {
        return false;
    }
    if (checksum_mode == HF_ZERO_SUM) {
        frame[HF_SUM_HIGH] = 0;
        frame[HF_SUM_LOW] = 0;
    }
    modem->expected_reply = command;
    modem->pending = true;
    if (!modem->io.write(frame, count)) {
        modem->pending = false;
        ++modem->stats.write_errors;
        return false;
    }
    return true;
}

/* Queries never replace the state machine's outstanding command. */
static void query(Hf6853 *modem, uint8_t command, uint8_t selector)
{
    uint8_t frame[HF6853_FRAME_OVERHEAD + 1];
    size_t size = hf6853_make_frame(frame, sizeof frame, command, HF_DIRECTION_HOST,
                                    HF_REQUEST, &selector, 1);
    if (!modem->io.write(frame, size)) {
        ++modem->stats.write_errors;
    }
}

void hf6853_query_quality(Hf6853 *modem)
{
    query(modem, HF_CMD_QUALITY, HF_QUALITY_SELECTOR);
}

void hf6853_query_version(Hf6853 *modem)
{
    query(modem, HF_CMD_VERSION, boot_commands[0].payload[0]);
}

void hf6853_recover(Hf6853 *modem, uint32_t now_ms)
{
    modem->io.power(false);
    modem->phase = HF6853_POWER_OFF;
    modem->phase_start_ms = now_ms;
    modem->rx_count = 0;
    modem->boot_step = 0;
    modem->pending = false;
    modem->ready = false;
    modem->boot_write_failed = false;
    modem->channel_busy = false;
    modem->receiving_call = false;
    modem->quality_valid = false;
    modem->asleep = false;
    modem->rx_slot = 0;
    modem->stream_config = 0;
    modem->ysf_capable = false;
    modem->ysf_tx_capable = false;
    modem->ysf_radio_id = false;
    modem->ysf_channel_tx = false;
    modem->stream_source[0] = 0;
    modem->stats.startup_sent = false;
    modem->call = (Hf6853Call){0};
    modem->events = (Hf6853Events){0};
}

void hf6853_discard_rx(Hf6853 *modem)
{
    /* A transport reset alone says nothing about frame validity. */
    modem->rx_count = 0;
}

void hf6853_receive(Hf6853 *modem, uint8_t byte, uint32_t now_ms)
{
    if (modem->phase == HF6853_POWER_OFF) {
        return;
    }
    if (modem->rx_count && now_ms - modem->last_rx_ms >= RX_GAP_MS) {
        ++modem->stats.invalid_frames;
        hf6853_discard_rx(modem);
    }
    modem->last_rx_ms = now_ms;
    modem->rx[modem->rx_count++] = byte;
    while (modem->rx_count) {
        uint8_t *frame = modem->rx;
        size_t consumed = 1;
        if (frame[HF_START] == HF6853_SOF) {
            if (modem->rx_count < HF6853_HEADER_SIZE) {
                return;
            }
            size_t length = ((size_t)frame[HF_LENGTH_HIGH] << 8) | frame[HF_LENGTH_LOW];
            if (length <= HF6853_MAX_PAYLOAD) {
                size_t total = HF6853_FRAME_OVERHEAD + length;
                if (modem->rx_count < total) {
                    return;
                }
                uint16_t received = (uint16_t)(((uint16_t)frame[HF_SUM_HIGH] << 8) | frame[HF_SUM_LOW]);
                if (frame[total - 1] == HF6853_EOF && checksum(frame, total) == received) {
                    accept_frame(modem, length, now_ms);
                    consumed = total;
                }
            }
            if (consumed == 1) {
                ++modem->stats.invalid_frames;
            }
        }
        modem->rx_count -= consumed;
        memmove(frame, frame + consumed, modem->rx_count);
    }
}

static void send_boot_step(Hf6853 *modem, uint32_t now_ms)
{
    if (modem->boot_step == sizeof boot_commands / sizeof boot_commands[0]) {
        if (modem->boot_write_failed) {
            hf6853_recover(modem, now_ms);
            return;
        }
        modem->stats.startup_sent = true;
        modem->phase = HF6853_LISTEN;
        return;
    }

    size_t step = modem->boot_step;
    uint8_t frame[HF6853_FRAME_OVERHEAD + 2];
    size_t count = hf6853_make_frame(frame, sizeof frame, boot_commands[step].command,
                                     HF_DIRECTION_HOST, HF_REQUEST,
                                     boot_commands[step].payload, boot_commands[step].length);
    modem->phase = HF6853_WAIT_REPLY;
    modem->reply_received = false;
    modem->phase_start_ms = now_ms;
    if (!modem->io.write(frame, count)) {
        ++modem->stats.write_errors;
        modem->boot_write_failed = true;
    }
}

void hf6853_tick(Hf6853 *modem, uint32_t now_ms)
{
    uint32_t elapsed = now_ms - modem->phase_start_ms;
    switch (modem->phase) {
    case HF6853_WAIT_READY:
        if (modem->ready) {
            send_boot_step(modem, now_ms);
        } else if (elapsed >= READY_TIMEOUT_MS) {
            ++modem->stats.timeouts;
            modem->io.power(false);
            modem->phase = HF6853_POWER_OFF;
            modem->phase_start_ms = now_ms;
            modem->rx_count = 0;
        }
        break;
    case HF6853_POWER_OFF:
        if (elapsed >= POWER_OFF_MS) {
            modem->ready = false;
            modem->io.power(true);
            modem->phase = HF6853_WAIT_READY;
            modem->phase_start_ms = now_ms;
        }
        break;
    case HF6853_WAIT_REPLY:
        if (modem->reply_received || elapsed >= BOOT_REPLY_MS) {
            if (!modem->reply_received) {
                ++modem->stats.timeouts;
            }
            ++modem->boot_step;
            send_boot_step(modem, now_ms);
        }
        break;
    case HF6853_LISTEN:
        break;
    }
}

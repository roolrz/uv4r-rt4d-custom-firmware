#include "hf6853.h"

#include <string.h>

enum { FRAME_START = 0x68, FRAME_END = 0x10, HEADER_SIZE = 8 };

/* Normal boot at 0x08007F60 in UV-4R V3.16. The payloads are opaque. */
static const struct {
    uint8_t command;
    uint8_t length;
    uint8_t payload[2];
} boot_commands[] = {
    {0x25, 1, {0x01}},
    {0x57, 2, {0x00, 0x00}},
    {0x45, 1, {0x02}},
    {0x48, 1, {0x0F}},
    {0x49, 2, {0x01, 0x00}},
    {0x4C, 1, {0x01}},
};

/* The stock checksum routine at 0x08002EA8 substitutes FF FF at offset 4. */
static uint16_t checksum(const uint8_t *bytes, size_t count)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < count; ++i) {
        uint32_t byte = i == 4 || i == 5 ? 0xffu : bytes[i];
        sum += (i & 1u) ? byte : byte << 8;
    }
    while (sum >> 16) {
        sum = (sum & 0xffffu) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

size_t hf6853_make_frame(uint8_t *out, size_t capacity, uint8_t command, uint8_t field2,
                         uint8_t field3, const uint8_t *payload, size_t length)
{
    if (out == NULL || length > HF6853_MAX_PAYLOAD ||
        capacity < HF6853_FRAME_OVERHEAD + length || (length && payload == NULL)) {
        return 0;
    }
    out[0] = FRAME_START;
    out[1] = command;
    out[2] = field2;
    out[3] = field3;
    out[6] = (uint8_t)(length >> 8);
    out[7] = (uint8_t)length;
    if (length) {
        memcpy(out + HEADER_SIZE, payload, length);
    }
    out[HEADER_SIZE + length] = FRAME_END;
    size_t total = HF6853_FRAME_OVERHEAD + length;
    uint16_t crc = checksum(out, total);
    out[4] = (uint8_t)(crc >> 8);
    out[5] = (uint8_t)crc;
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

static void accept_frame(Hf6853 *modem, size_t length, uint32_t now_ms)
{
    const uint8_t *frame = modem->rx;
    uint8_t command = frame[1];
    uint8_t status = frame[3];
    ++modem->stats.valid_frames;
    if (command == 0x1A) {
        modem->ready = status == 0;
    }
    if (modem->phase == HF6853_WAIT_REPLY && command == boot_commands[modem->boot_step].command) {
        modem->reply_received = status != 0xff;
    }
    if (command == 0x25 && status == 0 && length >= sizeof modem->stats.version) {
        memcpy(modem->stats.version, frame + HEADER_SIZE, sizeof modem->stats.version);
        modem->stats.version_received = true;
    }
    if (modem->phase == HF6853_LISTEN) {
        bool command_reply = command != HF6853_RUNTIME_PA_BIAS || (frame[2] == 0 && length == 0);
        if (modem->pending && command == modem->expected_reply && status != 0xff && command_reply) {
            modem->reply_status = status;
            modem->pending = false;
        }
        const uint8_t *payload = frame + HEADER_SIZE;
        uint8_t event = 0;
        if (command == 0x05 && status == 0 && length && modem->receiving_call) {
            modem->quality = payload[0];
            modem->quality_valid = true;
        } else if (command == 0x62 && length == 10 && !modem->rx_slot) {
            uint8_t slot = payload[9] & 3u;
            if (slot == 1u || slot == 2u) {
                modem->rx_slot = slot;
            }
        } else if (command == 0x06 && status == 0x60 && length >= 9) {
            modem->call.type = payload[0];
            modem->call.source = big32(payload + 5);
            modem->call.destination = big32(payload + 1);
            event = status;
        } else if (command == 0x06 && (status == 0x61 || status == 0x62 ||
                   (status >= 0x6c && status <= 0x6f) || status == 0x75)) {
            event = status;
        } else if (length && command == 0x59) {
            if (payload[0] == 0) {
                modem->channel_busy = false;
                modem->rx_slot = 0;
            } else if (payload[0] == 1) {
                if (modem->receiving_call) {
                    event = 0x6f;
                } else {
                    modem->channel_busy = true;
                    modem->busy_since_ms = now_ms;
                }
            }
        } else if (length && command == 0x04 && payload[0] == 3 && modem->receiving_call) {
            event = 0x6f;
        }
        if (event) {
            if (event == 0x60) {
                modem->receiving_call = true;
                modem->quality_valid = false;
            } else if (event == 0x6c || event == 0x6d || event == 0x6f) {
                modem->receiving_call = false;
                modem->quality_valid = false;
                modem->rx_slot = 0;
            }
            modem->call.state = event;
            ++modem->call.sequence;
        }
    }
}

bool hf6853_command(Hf6853 *modem, uint8_t command, uint8_t field3, const uint8_t *payload,
                    size_t length, bool raw)
{
    uint8_t frame[HF6853_FRAME_OVERHEAD + 129];
    if (modem->phase != HF6853_LISTEN) {
        return false;
    }
    size_t count = hf6853_make_frame(frame, sizeof frame, command, 1, field3, payload, length);
    if (count == 0) {
        return false;
    }
    if (raw) {
        frame[4] = 0;
        frame[5] = 0;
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

void hf6853_query_quality(Hf6853 *modem)
{
    /* Stock 0x08006C64 requests quality with command 05 and payload 02. */
    uint8_t frame[HF6853_FRAME_OVERHEAD + 1];
    size_t size = hf6853_make_frame(frame, sizeof frame, 0x05, 1, 1, (uint8_t[]){2}, 1);
    if (!modem->io.write(frame, size)) {
        ++modem->stats.write_errors;
    }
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
    modem->rx_slot = 0;
    modem->stats.startup_sent = false;
    modem->call = (Hf6853Call){0};
}

void hf6853_discard_rx(Hf6853 *modem)
{
    modem->rx_count = 0;
    ++modem->stats.invalid_frames;
}

void hf6853_receive(Hf6853 *modem, uint8_t byte, uint32_t now_ms)
{
    if (modem->phase == HF6853_POWER_OFF) {
        return;
    }
    if (modem->rx_count && now_ms - modem->last_rx_ms >= 50u) {
        hf6853_discard_rx(modem);
    }
    modem->last_rx_ms = now_ms;
    modem->rx[modem->rx_count++] = byte;
    while (modem->rx_count) {
        uint8_t *frame = modem->rx;
        size_t consumed = 1;
        if (frame[0] == FRAME_START) {
            if (modem->rx_count < HEADER_SIZE) {
                return;
            }
            size_t length = ((size_t)frame[6] << 8) | frame[7];
            if (length <= HF6853_MAX_PAYLOAD) {
                size_t total = HF6853_FRAME_OVERHEAD + length;
                if (modem->rx_count < total) {
                    return;
                }
                uint16_t received = (uint16_t)(((uint16_t)frame[4] << 8) | frame[5]);
                if (frame[total - 1] == FRAME_END && checksum(frame, total) == received) {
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
                                     1, 1, boot_commands[step].payload, boot_commands[step].length);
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
        } else if (elapsed >= 3000) {
            ++modem->stats.timeouts;
            modem->io.power(false);
            modem->phase = HF6853_POWER_OFF;
            modem->phase_start_ms = now_ms;
            modem->rx_count = 0;
        }
        break;
    case HF6853_POWER_OFF:
        if (elapsed >= 1000) {
            modem->ready = false;
            modem->io.power(true);
            modem->phase = HF6853_WAIT_READY;
            modem->phase_start_ms = now_ms;
        }
        break;
    case HF6853_WAIT_REPLY:
        if (modem->reply_received || elapsed >= 100) {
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

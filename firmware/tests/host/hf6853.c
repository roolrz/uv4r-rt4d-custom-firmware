#include "hf6853.h"

#include <assert.h>
#include <string.h>

static const uint8_t expected[][11] = {
    {0x68,0x25,1,1,0x95,0xc8,0,1,1,0x10},
    {0x68,0x57,1,1,0x86,0xa5,0,2,0,0,0x10},
    {0x68,0x45,1,1,0x94,0xa8,0,1,2,0x10},
    {0x68,0x48,1,1,0x87,0xa5,0,1,0x0f,0x10},
    {0x68,0x49,1,1,0x85,0xb3,0,2,1,0,0x10},
    {0x68,0x4c,1,1,0x95,0xa1,0,1,1,0x10},
};

static unsigned sent;
static bool powered;
static bool break_write;

static void power(bool on)
{
    powered = on;
}

static bool write_frame(const uint8_t *bytes, size_t size)
{
    assert(powered);
    assert(sent < sizeof expected / sizeof expected[0]);
    assert(size == expected[sent][7] + (size_t)HF6853_FRAME_OVERHEAD);
    assert(memcmp(bytes, expected[sent], size) == 0);
    ++sent;
    return !break_write;
}

static void receive_at(Hf6853 *modem, uint8_t command, uint8_t status, const uint8_t *payload,
                       size_t length, bool corrupt, uint32_t now)
{
    uint8_t frame[HF6853_FRAME_OVERHEAD + 9];
    size_t count = hf6853_make_frame(frame, sizeof frame, command, 1, status, payload, length);
    assert(count > 0);
    if (corrupt) {
        frame[4] ^= 1;
    }
    for (size_t i = 0; i < count; ++i) {
        hf6853_receive(modem, frame[i], now);
    }
}

static void receive_reply(Hf6853 *modem, uint8_t command, const uint8_t *payload,
                          size_t length, bool corrupt)
{
    receive_at(modem, command, 0, payload, length, corrupt, 4100);
}

int main(void)
{
    Hf6853 modem;
    hf6853_start(&modem, (Hf6853Io){power, write_frame}, UINT32_MAX - 100u);
    assert(powered);
    hf6853_tick(&modem, 2898u);
    assert(powered && sent == 0);
    hf6853_tick(&modem, 2899u);
    assert(!powered && modem.stats.timeouts == 1);
    hf6853_tick(&modem, 3899u);
    assert(powered && sent == 0);

    hf6853_receive(&modem, 0x68, 3900);
    hf6853_discard_rx(&modem);
    assert(modem.rx_count == 0 && modem.stats.invalid_frames == 0);
    hf6853_receive(&modem, 0x68, 3900);
    hf6853_receive(&modem, 0x33, 4099);
    assert(modem.stats.invalid_frames == 1);
    receive_reply(&modem, 0x1a, NULL, 0, true);
    hf6853_tick(&modem, 3900u);
    assert(sent == 0 && modem.stats.invalid_frames == 2);
    receive_reply(&modem, 0x1a, NULL, 0, false);
    hf6853_tick(&modem, 3901u);
    assert(sent == 1);

    static const uint8_t version[] = {0x01, 0x02, 0x00, 0x28};
    receive_reply(&modem, 0x25, version, sizeof version, false);
    hf6853_tick(&modem, 3902u);
    assert(sent == 2 && modem.stats.version_received);
    assert(memcmp(version, modem.stats.version, sizeof version) == 0);

    hf6853_tick(&modem, 4001u);
    assert(sent == 2);
    hf6853_tick(&modem, 4002u);
    assert(sent == 3 && modem.stats.timeouts == 2);
    for (unsigned i = 2; i < 6; ++i) {
        receive_reply(&modem, expected[i][1], NULL, 0, false);
        hf6853_tick(&modem, 4003u + i);
    }
    assert(sent == 6 && modem.phase == HF6853_LISTEN && modem.stats.startup_sent);

    uint8_t maximum[HF6853_FRAME_OVERHEAD + HF6853_MAX_PAYLOAD];
    uint8_t payload[HF6853_MAX_PAYLOAD] = {0};
    size_t count = hf6853_make_frame(maximum, sizeof maximum, 0x30, 1, 0, payload, sizeof payload);
    assert(count == sizeof maximum);
    uint32_t valid = modem.stats.valid_frames;
    for (size_t i = 0; i < count; ++i) {
        hf6853_receive(&modem, maximum[i], 4100);
    }
    assert(modem.stats.valid_frames == valid + 1);
    assert(hf6853_make_frame(maximum, sizeof maximum - 1, 1, 1, 1, payload, sizeof payload) == 0);

    static const uint8_t partial[] = {0x68, 0x06, 1, 0x60, 0, 0, 1, 0};
    for (size_t i = 0; i < sizeof partial; ++i) {
        hf6853_receive(&modem, partial[i], 4200);
    }
    assert(modem.rx_count == sizeof partial);
    receive_at(&modem, 6, 0x61, NULL, 0, false, 4250);
    assert(modem.rx_count == 0 && modem.call.sequence == 1 && modem.call.state == 0x61);
    receive_at(&modem, 6, 0x69, NULL, 0, false, 4251);
    assert(modem.call.sequence == 1);
    receive_at(&modem, 4, 0, (uint8_t[]){3}, 1, false, 4252);
    assert(modem.call.sequence == 1);
    receive_at(&modem, 0x59, 0, (uint8_t[]){1}, 1, false, 4253);
    assert(modem.call.sequence == 1 && modem.channel_busy && modem.busy_since_ms == 4253);
    receive_at(&modem, 0x59, 0, (uint8_t[]){0}, 1, false, 4254);
    assert(!modem.channel_busy);
    receive_at(&modem, 6, 0x60, (uint8_t[9]){2}, 9, false, 4255);
    assert(modem.call.state == 0x60);
    receive_at(&modem, 0x59, 0, (uint8_t[]){1}, 1, false, 4256);
    assert(modem.call.state == 0x6f && !modem.channel_busy);

    uint8_t sleep_frame[HF6853_FRAME_OVERHEAD];
    assert(hf6853_make_frame(sleep_frame, sizeof sleep_frame, HF_CMD_STOP_RX, HF_DIR_SLEEP, 0, NULL, 0) == sizeof sleep_frame);
    for (size_t i = 0; i < sizeof sleep_frame; ++i) {
        hf6853_receive(&modem, sleep_frame[i], 4260);
    }
    assert(modem.asleep && !modem.events.woke);
    assert(hf6853_make_frame(sleep_frame, sizeof sleep_frame, HF_CMD_STOP_RX, HF_DIR_WAKE, 0, NULL, 0) == sizeof sleep_frame);
    for (size_t i = 0; i < sizeof sleep_frame; ++i) {
        hf6853_receive(&modem, sleep_frame[i], 4262);
    }
    assert(!modem.asleep && modem.events.woke);
    modem.events = (Hf6853Events){0};
    receive_at(&modem, 6, HF_CALL_REPEATER_WAKING, NULL, 0, false, 4265);
    assert(modem.call.state == HF_CALL_REPEATER_WAKING && !modem.events.abort_tx);

    sent = 0;
    break_write = true;
    hf6853_start(&modem, (Hf6853Io){power, write_frame}, 0);
    receive_at(&modem, 0x1a, 0, NULL, 0, false, 1);
    for (uint32_t now = 1; now <= 601; now += 100) {
        hf6853_tick(&modem, now);
    }
    assert(sent == 6 && modem.stats.write_errors == 6 && !powered && modem.phase == HF6853_POWER_OFF);
    break_write = false;
    sent = 0;
    hf6853_tick(&modem, 1601);
    receive_at(&modem, 0x1a, 0, NULL, 0, false, 1602);
    hf6853_tick(&modem, 1602);
    assert(powered && sent == 1 && modem.phase == HF6853_WAIT_REPLY);
    return 0;
}

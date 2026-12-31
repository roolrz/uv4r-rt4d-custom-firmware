/* Consume the exact bytes from the browser test's simulated radio. */
#include "board.h"
#include "dmr.h"
#include "packet_store.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t contact[STOCK_CONTACT_SIZE], group[STOCK_RX_GROUP_SIZE];

static unsigned contact_slot = 2, group_slot = 1;

static bool read_record(uint32_t address, uint8_t *out, size_t size)
{
    if (address == STOCK_CONTACT_BASE + contact_slot * sizeof contact && size == sizeof contact)
        memcpy(out, contact, size);
    else if (address == STOCK_RX_GROUP_BASE + group_slot * sizeof group && size == sizeof group)
        memcpy(out, group, size);
    else return false;
    return true;
}

static uint8_t sent[64];
static bool speaker;
static bool write_frame(const uint8_t *p, size_t n)
{
    assert(n <= sizeof sent);
    memcpy(sent, p, n);
    return true;
}
static void power(bool on)
{
    (void)on;
}
static void event(Hf6853 *hf, unsigned op, unsigned status, const uint8_t *p, unsigned n, unsigned when)
{
    uint8_t buf[64];
    unsigned len = hf6853_make_frame(buf, sizeof buf, op, HF_DIRECTION_MODULE, status, p, n);
    assert(len);
    for (unsigned i = 0; i < len; i++) hf6853_receive(hf, buf[i], when);
}
static void check_stream(unsigned index)
{
    const unsigned base[] = {0xe6, 0xf0, 0xf5, 0xd8}, size[] = {22, 22, 30, 32}, version[] = {11, 11, 12, 13};
    unsigned cmd = base[index];
    uint8_t data[48];
    DmrProfile profile = {.tx_permitted = true};
    assert(fread(data, 48, 1, stdin) == 1);
    assert(stock_channel_decode(&profile.channel, data));
    assert(profile.channel.mode == STOCK_NXDN + index && !profile.channel.receive_only);
    data[16] ^= 1;
    StockChannel bad;
    assert(!stock_channel_decode(&bad, data));
    Hf6853 hf = {.phase = HF6853_LISTEN, .stats.startup_sent = true, .io = {power, write_frame}};
    uint8_t ver[] = {2, 0, 1, 10, 'Y', 'S', 'F', '4'};
    event(&hf, HF_CMD_VERSION, 0, ver, 8, 1);
    DmrRadio radio = {0};
    sent[1] = 0;
    dmr_tick(&radio, &hf, &profile, 2, DMR_SELECTED, true, true);
    assert(radio.status.stream_unavailable && !sent[1]);
    radio = (DmrRadio){0};
    Hf6853 combined = hf;
    ver[3] = 14;
    event(&combined, HF_CMD_VERSION, 0, ver, 8, 3);
    dmr_tick(&radio, &combined, &profile, 4, DMR_SELECTED, false, true);
    assert(sent[1] == cmd && sent[7] == size[index] && !radio.status.stream_unavailable);
    radio = (DmrRadio){0};
    sent[1] = 0;
    ver[3] = version[index];
    event(&hf, HF_CMD_VERSION, 0, ver, 8, 3);
    dmr_tick(&radio, &hf, &profile, 4, DMR_SELECTED, false, true);
    const uint8_t *p = sent + 8;
    assert(sent[1] == cmd && sent[7] == size[index] && p[0] == 0 && p[1] == 1);
    for (unsigned i = 0; i < 4; i++) {
        assert(p[2 + i] == (uint8_t)(14550000u >> (24 - 8 * i)));
        assert(p[6 + i] == (uint8_t)(14610000u >> (24 - 8 * i)));
    }
    assert(p[12] == 1 && p[13] == 44 && p[10] == (index == 3 ? 3 : 1) && p[11] == (index == 3 ? 15 : 1));
    if (index == 0) assert(!memcmp(p + 14, (uint8_t[]){0, 63, 0, 255, 255, 4, 210, 1}, 8));
    if (index == 1) assert(!memcmp(p + 14, (uint8_t[]){2, 147, 18, 52, 86, 255, 255, 0}, 8));
    if (index == 2) assert(!memcmp(p + 14, "N0TEST/PCQCQCQ  ", 16));
    if (index == 3) assert(!memcmp(p + 14, "M17-TEST1@ALL     ", 18));
    uint8_t token[] = {0, 1}, report[43] = {0, 1};
    event(&hf, cmd, 0, (uint8_t[]){0, 2}, 2, 6);
    assert(hf.pending);
    event(&hf, cmd, 0, token, 2, 7);
    dmr_tick(&radio, &hf, &profile, 8, DMR_SELECTED, false, true);
    assert(radio.status.phase == DMR_LISTENING);
    if (index < 2) report[6] = 42;
    if (index == 2) memcpy(report + 29, "N0TEST  ", 8);
    if (index == 3) report[13] = 81; /* Base 40 AB */
    event(&hf, cmd + 4, 0x60, report, index < 2 ? 10 : index == 2 ? 43 : 32, 10);
    dmr_tick(&radio, &hf, &profile, 11, DMR_SELECTED, false, true);
    assert(speaker && !strcmp(radio.status.stream_source, index < 2 ? "42" : index == 2 ? "N0TEST" : "AB"));
    if (index == 2) event(&hf, cmd + 4, 0x61, report, 5, 400);
    if (index >= 2) {
        dmr_tick(&radio, &hf, &profile, 600, DMR_SELECTED, false, true);
        assert(speaker);
    }
    event(&hf, cmd + 4, 0x6f, token, 2, 601);
    dmr_tick(&radio, &hf, &profile, 602, DMR_SELECTED, false, true);
    assert(!speaker);
    dmr_tick(&radio, &hf, &profile, 603, DMR_SELECTED, true, true);
    assert(sent[1] == cmd + 1 && sent[7] == 2 && radio.status.phase == DMR_KEYING);
    event(&hf, cmd + 1, 0, token, 2, 800);
    dmr_tick(&radio, &hf, &profile, 801, DMR_SELECTED, true, true);
    assert(radio.status.phase == DMR_TX);
    dmr_tick(&radio, &hf, &profile, 1620, DMR_SELECTED, true, true);
    assert(sent[1] == cmd + 3);
    dmr_tick(&radio, &hf, &profile, 1621, DMR_SELECTED, false, true);
    assert(sent[1] == cmd + 2);
    event(&hf, cmd + 3, 0, token, 2, 1622);
    assert(hf.pending);
    event(&hf, cmd + 2, 0, token, 2, 1800);
    dmr_tick(&radio, &hf, &profile, 1801, DMR_SELECTED, false, true);
    assert(radio.status.phase == DMR_LISTENING);
}

void board_dmr_speaker(bool enabled) { speaker=enabled; }
void board_tx_band(bool uhf) { (void)uhf; }
bool board_ptt_pressed(void) { return false; }
bool board_device_uid(uint32_t words[3]) { (void)words; return false; }

static void check_defaults(void)
{
    uint8_t settings[4096], record[STOCK_RECORD_SIZE], raw_zone[STOCK_ZONE_SIZE];
    PacketModes modes;
    MdcMap legacy = {0};
    StockChannel channel;
    StockZone zone;
    DmrProfile profile;
    const uint32_t rx[] = {14550000, 43800000, 14464000, 43850000};
    assert(fread(settings, sizeof settings, 1, stdin) == 1);
    assert(stock_le16(settings + 12) == 0xabcd);
    assert(packet_modes_decode(&modes, settings + MODES_ADDRESS - 0x2000));
    for (unsigned i = 0; i < 4; i++) {
        assert(fread(record, sizeof record, 1, stdin) == 1);
        assert(stock_channel_decode(&channel, record));
        assert(channel.receive_only && channel.rx_10hz == rx[i] && channel.tx_10hz == rx[i]);
        assert(channel.mode == (i == 3 ? STOCK_DMR : STOCK_ANALOG));
        assert(packet_mode(&modes, &legacy, i) == (i == 2 ? APRS_LISTEN : PACKET_OFF));
    }
    contact_slot = group_slot = 0;
    assert(fread(contact, sizeof contact, 1, stdin) == 1);
    assert(fread(group, sizeof group, 1, stdin) == 1);
    assert(dmr_load(&profile, &channel, settings, 0, read_record) == DMR_PROFILE_READY);
    assert(!profile.tx_permitted && profile.radio_id == 1 && profile.contact_id == 9);
    assert(profile.group_count == 1 && profile.groups[0] == 9);
    assert(fread(raw_zone, sizeof raw_zone, 1, stdin) == 1);
    assert(stock_zone_decode(&zone, raw_zone) && zone.count == 4);
    for (unsigned i = 0; i < 4; ++i) assert(zone.members[i] == i);
}

int main(void)
{
    uint8_t settings[DMR_SETTINGS_SIZE], record[STOCK_RECORD_SIZE];
    assert(fread(settings, sizeof settings, 1, stdin) == 1);
    assert(fread(record, sizeof record, 1, stdin) == 1);
    assert(fread(contact, sizeof contact, 1, stdin) == 1);
    assert(fread(group, sizeof group, 1, stdin) == 1);
    StockChannel channel;
    DmrProfile profile;
    assert(stock_channel_decode(&channel, record));
    assert(channel.contact == 2 && channel.rx_group == 2);
    assert(dmr_load(&profile, &channel, settings, 0, read_record) == DMR_PROFILE_READY);
    assert(profile.radio_id == 0x16776415 && profile.contact_type == 2);
    assert(profile.contact_id == 0x12345 && profile.group_count == 1 && profile.groups[0] == 0x12345);
    assert(fread(record, sizeof record, 1, stdin) == 1);
    assert(stock_channel_decode(&channel, record));
    assert(channel.mode == STOCK_YSF && !channel.receive_only && channel.rx_10hz == 14550000);
    assert(channel.tx_10hz == 14610000 && channel.power == 1 && channel.tx_limit_ms == 300000 && channel.ysf.tx_dg == 99 && channel.ysf.rx_dg == 0);
    assert(!strcmp(channel.ysf.call, "BG1ABC-1"));
    assert(dmr_load(&profile, &channel, settings, 0, read_record) == DMR_PROFILE_UNSUPPORTED);
    record[0] ^= 16;
    assert(!stock_channel_decode(&channel, record));
    for(unsigned i=0;i<4;i++) check_stream(i);
    check_defaults();
    puts("PASS browser codeplug -> recovery defaults, DMR, YSF and four HF voice modes, version gates and PTT");
}

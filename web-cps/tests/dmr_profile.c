/* Consume the exact bytes from the browser test's simulated radio. */
#include "board.h"
#include "dmr.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t contact[STOCK_CONTACT_SIZE], group[STOCK_RX_GROUP_SIZE];

static bool read_record(uint32_t address, uint8_t *out, size_t size)
{
    if (address == STOCK_CONTACT_BASE + 2 * sizeof contact && size == sizeof contact)
        memcpy(out, contact, size);
    else if (address == STOCK_RX_GROUP_BASE + sizeof group && size == sizeof group)
        memcpy(out, group, size);
    else return false;
    return true;
}

void board_dmr_speaker(bool enabled) { (void)enabled; }
void board_tx_band(bool uhf) { (void)uhf; }
bool board_ptt_pressed(void) { return false; }
bool board_device_uid(uint32_t words[3]) { (void)words; return false; }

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
    puts("PASS browser codeplug -> firmware DMR and YSF profiles");
}

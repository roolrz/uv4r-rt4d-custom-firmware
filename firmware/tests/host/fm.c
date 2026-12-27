#include "codeplug.h"
#include "fm.h"
#include "vfo_store.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t vfo_nor[VFO_NOR_SECTOR];
static unsigned vfo_erases;
static unsigned vfo_writes;
static unsigned vfo_fail_write;

static bool read_vfo_test(uint32_t address, uint8_t *out, size_t size)
{
    assert(address >= STOCK_VFO_BASE && address + size <= STOCK_VFO_BASE + sizeof vfo_nor);
    memcpy(out, vfo_nor + address - STOCK_VFO_BASE, size);
    return true;
}

static bool program_vfo_test(uint32_t address, const uint8_t *in, size_t size)
{
    assert(address >= STOCK_VFO_BASE && address + size <= STOCK_VFO_BASE + sizeof vfo_nor);
    assert(size == VFO_NOR_PAGE && address % VFO_NOR_PAGE == 0);
    if (++vfo_writes == vfo_fail_write) {
        return false;
    }
    memcpy(vfo_nor + address - STOCK_VFO_BASE, in, size);
    return true;
}

static bool erase_vfo_test(uint32_t address)
{
    assert(address == STOCK_VFO_BASE);
    ++vfo_erases;
    memset(vfo_nor, 0xff, sizeof vfo_nor);
    return true;
}

static void test_vfo_save(void)
{
    static uint8_t vfo_sector[VFO_NOR_SECTOR];
    VfoStore store = {.read = read_vfo_test, .program = program_vfo_test, .erase = erase_vfo_test,
                      .sector = vfo_sector};
    uint8_t working[2][STOCK_RECORD_SIZE] = {0};
    uint8_t state[STOCK_STATE_SIZE] = {[1] = 1, [5] = 10};
    const StockChannel changes = {.rx_10hz = 14550625, .tx_10hz = 14510000, .tx_limit_ms = 60000,
                                  .power = 1, .tx_admit = 2, .narrow = true,
                                  .tx_tone = {.kind = TONE_CTCSS, .value = 885}};
    memset(vfo_nor, 0x5a, sizeof vfo_nor);
    memset(working[0], 0x5a, sizeof working[0]);
    stock_fm_encode(working[1], &changes);
    StockChannel roundtrip;
    assert(stock_channel_decode(&roundtrip, working[1]));
    assert(roundtrip.mode == STOCK_ANALOG && roundtrip.narrow && roundtrip.power == 1);
    assert(roundtrip.tx_tone.kind == TONE_CTCSS && roundtrip.tx_tone.value == 885);
    assert(roundtrip.rx_10hz == 14550625 && roundtrip.tx_10hz == 14510000 &&
           roundtrip.tx_limit_ms == 60000 && roundtrip.tx_admit == 2);
    vfo_fail_write = 3;
    assert(!vfo_store_save(&store, working, state) && store.pending);
    assert(vfo_erases == 1 && vfo_writes == 3);
    assert(vfo_store_save(&store, working, state) && !store.pending);
    assert(vfo_erases == 2 && vfo_writes == 3 + VFO_NOR_SECTOR / VFO_NOR_PAGE);
    assert(memcmp(vfo_nor, working, sizeof working) == 0);
    assert(memcmp(vfo_nor + sizeof working, state, sizeof state) == 0);
    for (unsigned i = sizeof working + sizeof state; i < sizeof vfo_nor; ++i) {
        assert(vfo_nor[i] == 0x5a);
    }
    assert(vfo_store_save(&store, working, state) && vfo_erases == 2);
}

static uint8_t channel_pages[512];
static unsigned channel_program_calls;
static unsigned channel_fail_on;

static bool read_channel_pages(uint32_t address, uint8_t *out, size_t size)
{
    assert(address >= STOCK_CHANNEL_BASE && address + size <= STOCK_CHANNEL_BASE + sizeof channel_pages);
    memcpy(out, channel_pages + address - STOCK_CHANNEL_BASE, size);
    return true;
}

static bool program_channel_pages(uint32_t address, const uint8_t *data, size_t size)
{
    assert(address >= STOCK_CHANNEL_BASE && address + size <= STOCK_CHANNEL_BASE + sizeof channel_pages);
    assert(address % 256u + size <= 256u);
    if (++channel_program_calls == channel_fail_on) {
        return false;
    }
    uint8_t *target = channel_pages + address - STOCK_CHANNEL_BASE;
    for (unsigned i = 0; i < size; ++i) {
        assert((target[i] & data[i]) == data[i]);
        target[i] &= data[i];
    }
    return true;
}

static void test_new_channel(void)
{
    unsigned slot = 5;
    unsigned offset = slot * STOCK_RECORD_SIZE;
    uint8_t record[STOCK_RECORD_SIZE] = {0};
    StockChannel fm = {.rx_10hz = 14550000, .tx_10hz = 14550000};
    stock_fm_encode(record, &fm);
    memset(channel_pages, 0xff, sizeof channel_pages);
    channel_fail_on = 2;
    assert(!stock_save_new_channel(slot, record, read_channel_pages, program_channel_pages));
    assert(channel_pages[offset] == 0xff);
    assert(!stock_channel_decode(&fm, channel_pages + offset));
    assert(stock_save_new_channel(slot, record, read_channel_pages, program_channel_pages));
    assert(memcmp(channel_pages + offset, record, sizeof record) == 0);
    unsigned writes = channel_program_calls;
    assert(stock_save_new_channel(slot, record, read_channel_pages, program_channel_pages));
    record[32] = 'A';
    assert(!stock_save_new_channel(slot, record, read_channel_pages, program_channel_pages));
    assert(channel_program_calls == writes);
    assert(channel_pages[offset - 1] == 0xff && channel_pages[offset + sizeof record] == 0xff);
}

static void test_channel_format(void)
{
    /* V3.16 stock VFO templates at 0x08024C0B and 0x08024C3B. */
    uint8_t dmr[STOCK_RECORD_SIZE] = {0x00,0x10,0x40,0x04,0,0xb4,0xf2,0x97,2,0xb4,0xf2,0x97,2};
    uint8_t analog[STOCK_RECORD_SIZE] = {0x40,0x10,0x40,0x04,0,0x10,0x19,0x9d,2,0x10,0x19,0x9d,2};
    StockChannel channel;
    assert(stock_channel_decode(&channel, dmr));
    assert(channel.mode == STOCK_DMR);
    assert(channel.rx_10hz == 43512500 && channel.tx_10hz == 43512500);
    dmr[0] |= 0x20;
    dmr[3] = 0x48;
    assert(stock_channel_decode(&channel, dmr) && channel.tx_admit == 2 && channel.transmit_only && !channel.receive_only);
    assert(stock_channel_decode(&channel, analog));
    assert(channel.mode == STOCK_ANALOG && channel.modulation == 0 &&
           !channel.narrow && channel.rx_tone.kind == TONE_NONE);
    assert(channel.rx_10hz == 43850000 && channel.tx_10hz == 43850000);
    assert(channel.tx_limit_ms == 0);
    analog[0] |= 0x10;
    analog[3] = 0x48;
    assert(stock_channel_decode(&channel, analog) && channel.tx_admit == 1 && channel.receive_only && !channel.transmit_only);
    analog[2] = 0x45;
    analog[4] = 0x42;
    analog[14] = 0x10;
    analog[9] = 0x11;
    assert(stock_channel_decode(&channel, analog));
    assert(channel.narrow && channel.rx_tone.kind == TONE_CTCSS && channel.tx_10hz == 43850001);
    assert(channel.tx_limit_ms == 45000);
    analog[4] = 0x48;
    analog[14] = 0;
    assert(stock_channel_decode(&channel, analog) && channel.signaling == 4);
    memset(analog + 9, 0, 4);
    assert(!stock_channel_decode(&channel, analog));
    memset(analog, 0xff, sizeof analog);
    assert(!stock_channel_decode(&channel, analog));
}

static void test_tones(void)
{
    RadioTone ctcss = {.kind = TONE_CTCSS, .value = 885};
    assert(radio_tone_valid(ctcss));
    assert(!radio_tone_matches(ctcss, 0x0002));
    assert(radio_tone_matches(ctcss, 0x0402));
    assert(!radio_tone_matches(ctcss, 0x1402));
    RadioTone dcs = {.kind = TONE_DCS, .value = 023};
    assert(radio_tone_valid(dcs));
    assert(radio_tone_dcs_word(dcs) == 0x763813);
    assert(radio_tone_matches(dcs, 0x4002));
    assert(!radio_tone_matches(dcs, 0x8002));
    dcs.kind = TONE_DCS_REVERSE;
    assert(radio_tone_matches(dcs, 0x8002));
    assert(!radio_tone_matches(dcs, 0x4002));
    dcs.alternate_word = true;
    assert(radio_tone_dcs_word(dcs) == 0x55283b);
}

static void test_frequency_and_calibration(void)
{
    FmBand band;
    assert(fm_band(13600000, &band) && band == FM_VHF);
    assert(fm_band(48000000, &band) && band == FM_UHF);
    assert(!fm_band(39999999, &band));
    assert(!fm_band(48000001, &band));
    assert(fm_step_frequency(17400000, 3, true) == 13600000);
    assert(fm_step_frequency(13600000, 3, false) == 17400000);
    assert(fm_step_frequency(48000000, 3, true) == 40000000);
    assert(fm_step_frequency(40000000, 3, false) == 48000000);
    assert(fm_step_frequency(14550000, 10, true) == 14550625);
    assert(fm_step_frequency(14550000, FM_DEFAULT_STEP, true) == 14550025);
    assert(fm_step_frequency(14550000, 20, true) == 15050000);

    FmSettings settings = {.frequency_10hz = 14550000, .squelch = 3};
    FmTuning tuning;
    assert(fm_tuning(&fm_factory_calibration, &settings, &tuning));
    assert(tuning.frequency_10hz == 14550000 && !tuning.uhf);
    assert(tuning.noise_threshold == 0x342e && tuning.rssi_threshold == 0x514b);
    settings.narrow = true;
    assert(fm_tuning(&fm_factory_calibration, &settings, &tuning));
    assert(tuning.noise_threshold == 0x322c);
    settings.frequency_10hz = 48000000;
    assert(fm_tuning(&fm_factory_calibration, &settings, &tuning));
    assert(tuning.frequency_10hz == 48000050 && tuning.uhf);
    FmCalibration saved = fm_factory_calibration;
    saved.row[FM_UHF][0] = 0xff;
    saved.row[FM_UHF][1] = 0x7f;
    saved.row[FM_UHF][111] = 60;
    assert(fm_tuning(&saved, &settings, &tuning));
    assert(tuning.frequency_10hz == 47999999 && tuning.rssi_threshold == 0x423c);
    settings.squelch = 11;
    assert(!fm_tuning(&saved, &settings, &tuning));
}

static void test_scan_timing(void)
{
    assert(!fm_scan_advance(700, 0, 0, true));
    assert(!fm_scan_advance(679, 500, 0, false));
    assert(fm_scan_advance(680, 500, 0, false));
    assert(!fm_scan_advance(899, 500, 400, false));
    assert(fm_scan_advance(900, 500, 400, false));
    assert(fm_scan_advance(400, UINT32_MAX - 40, UINT32_MAX - 120, false));
    assert(stock_timeout_ms(0) == 0);
    assert(stock_timeout_ms(3) == 15000);
    assert(stock_timeout_ms(4) == 30000);
}

int main(void)
{
    test_channel_format();
    test_frequency_and_calibration();
    test_scan_timing();
    test_tones();
    test_vfo_save();
    test_new_channel();
    puts("Stock channels, FM calibration, scan, VFO save and interrupted channel creation OK");
    return 0;
}

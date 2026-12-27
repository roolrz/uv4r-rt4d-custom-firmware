#include "sms.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { BASE = SMS_PRESET_BASE - SMS_SECTOR_SIZE, END = SMS_INBOX_BASE + SMS_SECTOR_SIZE };
static uint8_t nor[END - BASE];
static unsigned programs, erases;
static uint32_t last_read, last_erase, program_limit;
static unsigned fail_program;
static bool commit_before_failure;

static uint8_t *at(uint32_t address)
{
    assert(address >= BASE && address < END);
    return nor + (address - BASE);
}

static bool read_nor(uint32_t address, uint8_t *data, size_t size)
{
    assert(size <= END - address);
    last_read = address;
    memcpy(data, at(address), size);
    return true;
}

static bool program_page(uint32_t address, const uint8_t *data, size_t size)
{
    assert(address >= SMS_PRESET_BASE && address < program_limit && size <= program_limit - address);
    assert(size && size <= SMS_RECORD_SIZE - address % SMS_RECORD_SIZE);
    uint8_t *destination = at(address);
    bool fail = ++programs == fail_program;
    size_t written = fail && !commit_before_failure ? (size + 1) / 2 : size;
    for (size_t i = 0; i < written; ++i) {
        assert((destination[i] & data[i]) == data[i]);
        destination[i] &= data[i];
    }
    return !fail;
}

static bool erase_sector(uint32_t address)
{
    assert(address == SMS_PRESET_BASE);
    ++erases;
    last_erase = address;
    memset(at(address), 0xff, SMS_SECTOR_SIZE);
    return true;
}

static void seed(uint32_t base, unsigned slot, SmsFolder folder, uint8_t body)
{
    uint8_t *record = at(base + slot * SMS_RECORD_SIZE);
    memset(record, 0, SMS_RECORD_SIZE);
    record[0] = (uint8_t)folder;
    record[SMS_BODY_OFFSET] = body;
}

static uint8_t sms_sector[SMS_SECTOR_SIZE];

static void reset(SmsStore *store, uint32_t limit)
{
    memset(nor, 0xff, sizeof nor);
    *store = (SmsStore){.io = {read_nor, program_page, erase_sector}, .preset_sector = sms_sector};
    programs = erases = fail_program = last_read = last_erase = 0;
    commit_before_failure = false;
    program_limit = limit;
}

static void draft_boundary(void)
{
    SmsStore store;
    reset(&store, SMS_INBOX_BASE);
    for (unsigned i = 0; i < SMS_DRAFT_CAPACITY - 1u; ++i) {
        seed(SMS_DRAFT_BASE, i, SMS_DRAFT, 'D');
    }
    seed(SMS_PRESET_BASE, 0, SMS_PRESET, 'P');
    /* Simulate a legacy draft that already spilled into the inbox. */
    seed(SMS_INBOX_BASE, 0, SMS_DRAFT, 'X');
    seed(SMS_INBOX_BASE, 1, SMS_INBOX, 'I');
    uint8_t inbox[2 * SMS_RECORD_SIZE];
    memcpy(inbox, at(SMS_INBOX_BASE), sizeof inbox);
    assert(SMS_DRAFT_CAPACITY == 112);
    assert(sms_save_draft(&store, at(SMS_PRESET_BASE)) == SMS_OK);
    uint8_t *last = at(SMS_INBOX_BASE - SMS_RECORD_SIZE);
    assert(last[0] == SMS_DRAFT && last[SMS_BODY_OFFSET] == 'P');
    assert(programs == 2 && erases == 0);
    assert(sms_save_draft(&store, at(SMS_PRESET_BASE)) == SMS_FULL);
    assert(last_read == SMS_INBOX_BASE - SMS_RECORD_SIZE);
    assert(programs == 2 && erases == 0);
    uint8_t record[SMS_RECORD_SIZE];
    assert(sms_read(&store, SMS_DRAFT, 112, record) == SMS_EMPTY);
    assert(memcmp(inbox, at(SMS_INBOX_BASE), sizeof inbox) == 0);
}

static void preset_deletion(void)
{
    SmsStore store;
    reset(&store, SMS_DRAFT_BASE);
    memset(at(BASE), 0x51, SMS_SECTOR_SIZE);
    memset(at(SMS_DRAFT_BASE), 0x3d, END - SMS_DRAFT_BASE);
    seed(SMS_DRAFT_BASE, 0, SMS_DRAFT, 'D');
    seed(SMS_INBOX_BASE, 0, SMS_INBOX, 'I');
    static uint8_t outside[END - SMS_DRAFT_BASE];
    memcpy(outside, at(SMS_DRAFT_BASE), sizeof outside);
    for (unsigned i = 0; i < 16; ++i) {
        seed(SMS_PRESET_BASE, i, SMS_PRESET, 'A' + i);
    }
    assert(sms_delete_preset(&store, 16) == SMS_EMPTY);
    assert(erases == 0 && programs == 0);
    assert(sms_delete_preset(&store, 7) == SMS_OK);
    assert(erases == 1 && last_erase == SMS_PRESET_BASE);
    unsigned count;
    assert(sms_count(&store, SMS_PRESET, &count) == SMS_OK && count == 15);
    uint8_t record[SMS_RECORD_SIZE];
    for (unsigned i = 0; i < count; ++i) {
        assert(sms_read(&store, SMS_PRESET, i, record) == SMS_OK);
        assert(record[SMS_BODY_OFFSET] == 'A' + i + (i >= 7));
    }
    for (unsigned i = 0; i < SMS_RECORD_SIZE; ++i) {
        assert(at(SMS_DRAFT_BASE - SMS_RECORD_SIZE)[i] == 0xff);
    }
    assert(memcmp(outside, at(SMS_DRAFT_BASE), sizeof outside) == 0);
    for (unsigned i = 0; i < SMS_SECTOR_SIZE; ++i) {
        assert(at(BASE)[i] == 0x51);
    }
}

static void failed_writes(void)
{
    SmsStore store;
    reset(&store, SMS_INBOX_BASE);
    seed(SMS_PRESET_BASE, 0, SMS_PRESET, 'A');
    seed(SMS_PRESET_BASE, 1, SMS_PRESET, 'B');
    fail_program = 1;
    assert(sms_save_draft(&store, at(SMS_PRESET_BASE)) == SMS_IO_ERROR);
    unsigned count;
    assert(sms_count(&store, SMS_DRAFT, &count) == SMS_OK && count == 0);
    assert(sms_save_draft(&store, at(SMS_PRESET_BASE + SMS_RECORD_SIZE)) == SMS_IO_ERROR);
    assert(sms_save_draft(&store, at(SMS_PRESET_BASE)) == SMS_OK);
    assert(sms_count(&store, SMS_DRAFT, &count) == SMS_OK && count == 1);

    fail_program = programs + 2;
    commit_before_failure = true;
    assert(sms_save_draft(&store, at(SMS_PRESET_BASE)) == SMS_IO_ERROR);
    unsigned written = programs;
    assert(sms_save_draft(&store, at(SMS_PRESET_BASE)) == SMS_OK);
    assert(programs == written);
    assert(sms_count(&store, SMS_DRAFT, &count) == SMS_OK && count == 2);

    reset(&store, SMS_INBOX_BASE);
    seed(SMS_PRESET_BASE, 0, SMS_PRESET, 'A');
    seed(SMS_DRAFT_BASE, 0, SMS_INBOX, 'I');
    assert(sms_save_draft(&store, at(SMS_PRESET_BASE)) == SMS_IO_ERROR);
    assert(!store.draft_pending && programs == 0 && erases == 0);
    assert(at(SMS_DRAFT_BASE)[SMS_BODY_OFFSET] == 'I');

    reset(&store, SMS_DRAFT_BASE);
    seed(SMS_PRESET_BASE, 0, SMS_PRESET, 'A');
    seed(SMS_PRESET_BASE, 1, SMS_PRESET, 'B');
    seed(SMS_PRESET_BASE, 2, SMS_PRESET, 'C');
    /* Leave unknown bytes after the first unused slot. */
    *at(SMS_PRESET_BASE + 12u * SMS_RECORD_SIZE + 32u) = 0x42;
    fail_program = 3;
    assert(sms_delete_preset(&store, 0) == SMS_IO_ERROR);
    assert(sms_count(&store, SMS_PRESET, &count) == SMS_IO_ERROR);
    assert(sms_delete_preset(&store, 1) == SMS_IO_ERROR);
    assert(erases == 1);
    assert(sms_delete_preset(&store, 0) == SMS_OK);
    assert(sms_count(&store, SMS_PRESET, &count) == SMS_OK && count == 2);
    assert(at(SMS_PRESET_BASE)[SMS_BODY_OFFSET] == 'B');
    assert(at(SMS_PRESET_BASE + SMS_RECORD_SIZE)[SMS_BODY_OFFSET] == 'C');
    assert(*at(SMS_PRESET_BASE + 12u * SMS_RECORD_SIZE + 32u) == 0x42);
}

int main(void)
{
    draft_boundary();
    preset_deletion();
    failed_writes();
    puts("SMS draft boundary, preset isolation and failed-write recovery OK");
}

#include "sms.h"

#include <string.h>

_Static_assert(SMS_PRESET_BASE % SMS_SECTOR_SIZE == 0 && SMS_PRESET_BASE + SMS_SECTOR_SIZE == SMS_DRAFT_BASE,
               "preset erase must end before the draft area");
_Static_assert(SMS_DRAFT_BASE + SMS_DRAFT_CAPACITY * SMS_RECORD_SIZE == SMS_INBOX_BASE,
               "draft slots must end at the inbox boundary");

static const struct {
    uint32_t base;
    unsigned capacity;
} folders[SMS_FOLDER_COUNT] = {
    [SMS_PRESET] = {SMS_PRESET_BASE, SMS_SECTOR_SIZE / SMS_RECORD_SIZE},
    [SMS_DRAFT] = {SMS_DRAFT_BASE, SMS_DRAFT_CAPACITY},
    [SMS_INBOX] = {SMS_INBOX_BASE, 128},
    [SMS_SENT] = {SMS_SENT_BASE, 128},
};

static uint32_t record_address(SmsFolder folder, unsigned slot)
{
    return folders[folder].base + slot * SMS_RECORD_SIZE;
}

SmsResult sms_count(SmsStore *store, SmsFolder folder, unsigned *count)
{
    *count = 0;
    if ((unsigned)folder >= SMS_FOLDER_COUNT || (folder == SMS_PRESET && store->preset_pending)) {
        return SMS_IO_ERROR;
    }
    while (*count < folders[folder].capacity) {
        uint8_t type;
        if (!store->io.read(record_address(folder, *count), &type, sizeof type)) {
            return SMS_IO_ERROR;
        }
        if (type != (uint8_t)folder) {
            break;
        }
        ++*count;
    }
    return SMS_OK;
}

SmsResult sms_read(SmsStore *store, SmsFolder folder, unsigned slot, uint8_t record[SMS_RECORD_SIZE])
{
    if ((unsigned)folder >= SMS_FOLDER_COUNT || slot >= folders[folder].capacity) {
        return SMS_EMPTY;
    }
    if ((folder == SMS_PRESET && store->preset_pending) ||
        !store->io.read(record_address(folder, slot), record, SMS_RECORD_SIZE)) {
        return SMS_IO_ERROR;
    }
    return record[0] == (uint8_t)folder ? SMS_OK : SMS_EMPTY;
}

typedef enum { RECORD_WRITTEN, RECORD_RETRY, RECORD_OCCUPIED } WriteResult;

static WriteResult write_record(SmsStore *store, uint32_t address, const uint8_t record[SMS_RECORD_SIZE])
{
    uint8_t existing[SMS_RECORD_SIZE];
    if (!store->io.read(address, existing, sizeof existing)) {
        return RECORD_RETRY;
    }
    if (memcmp(existing, record, sizeof existing) == 0) {
        return RECORD_WRITTEN;
    }
    if (existing[0] != 0xff) {
        return RECORD_OCCUPIED;
    }
    for (size_t i = 1; i < sizeof existing; ++i) {
        if ((existing[i] & record[i]) != record[i]) {
            return RECORD_OCCUPIED;
        }
    }
    /* The stock scanner sees the folder byte only after the rest is verified. */
    if (memcmp(existing + 1, record + 1, sizeof existing - 1) != 0 &&
        (!store->io.program(address + 1, record + 1, sizeof existing - 1) ||
         !store->io.read(address, existing, sizeof existing) ||
         existing[0] != 0xff || memcmp(existing + 1, record + 1, sizeof existing - 1) != 0)) {
        return RECORD_RETRY;
    }
    if (record[0] != 0xff &&
        (!store->io.program(address, record, 1) ||
         !store->io.read(address, existing, sizeof existing) ||
         memcmp(existing, record, sizeof existing) != 0)) {
        return RECORD_RETRY;
    }
    return RECORD_WRITTEN;
}

SmsResult sms_save_draft(SmsStore *store, const uint8_t record[SMS_RECORD_SIZE])
{
    if (store->draft_pending) {
        if (memcmp(store->draft_record + 1, record + 1, SMS_RECORD_SIZE - 1) != 0) {
            return SMS_IO_ERROR;
        }
    } else {
        unsigned count;
        SmsResult result = sms_count(store, SMS_DRAFT, &count);
        if (result != SMS_OK) {
            return result;
        }
        if (count == SMS_DRAFT_CAPACITY) {
            return SMS_FULL;
        }
        store->draft_address = record_address(SMS_DRAFT, count);
        memcpy(store->draft_record, record, SMS_RECORD_SIZE);
        store->draft_record[0] = SMS_DRAFT;
        store->draft_pending = true;
    }
    WriteResult result = write_record(store, store->draft_address, store->draft_record);
    store->draft_pending = result == RECORD_RETRY;
    return result == RECORD_WRITTEN ? SMS_OK : SMS_IO_ERROR;
}

SmsResult sms_delete_preset(SmsStore *store, unsigned slot)
{
    if (!store->preset_sector) {
        return SMS_IO_ERROR;
    }
    if (store->preset_pending) {
        if (slot != store->preset_slot) {
            return SMS_IO_ERROR;
        }
    } else {
        unsigned count;
        SmsResult result = sms_count(store, SMS_PRESET, &count);
        if (result != SMS_OK) {
            return result;
        }
        if (slot >= count) {
            return SMS_EMPTY;
        }
        if (!store->io.read(SMS_PRESET_BASE, store->preset_sector, SMS_SECTOR_SIZE)) {
            return SMS_IO_ERROR;
        }
        size_t offset = slot * SMS_RECORD_SIZE;
        memmove(store->preset_sector + offset, store->preset_sector + offset + SMS_RECORD_SIZE,
                (count - slot - 1u) * SMS_RECORD_SIZE);
        memset(store->preset_sector + (count - 1u) * SMS_RECORD_SIZE, 0xff, SMS_RECORD_SIZE);
        store->preset_slot = slot;
        store->preset_pending = true;
    }
    if (!store->io.erase(SMS_PRESET_BASE)) {
        return SMS_IO_ERROR;
    }
    for (size_t offset = 0; offset < SMS_SECTOR_SIZE; offset += SMS_RECORD_SIZE) {
        uint32_t address = SMS_PRESET_BASE + offset;
        const uint8_t *page = store->preset_sector + offset;
        if (write_record(store, address, page) != RECORD_WRITTEN) {
            return SMS_IO_ERROR;
        }
    }
    store->preset_pending = false;
    return SMS_OK;
}

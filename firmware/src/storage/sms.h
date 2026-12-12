#ifndef SMS_H
#define SMS_H

#include "spi_nor.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    SMS_RECORD_SIZE = 256,
    SMS_BODY_OFFSET = 0x38,
    SMS_BODY_SIZE = 160,
    SMS_SECTOR_SIZE = NOR_SECTOR_SIZE,
    SMS_PRESET_BASE = 0xd6000,
    SMS_DRAFT_BASE = 0xd7000,
    SMS_INBOX_BASE = 0xde000,
    SMS_SENT_BASE = 0xe7000,
    SMS_DRAFT_CAPACITY = (SMS_INBOX_BASE - SMS_DRAFT_BASE) / SMS_RECORD_SIZE,
};

typedef enum { SMS_PRESET, SMS_DRAFT, SMS_INBOX, SMS_SENT, SMS_FOLDER_COUNT } SmsFolder;
typedef enum { SMS_OK, SMS_EMPTY, SMS_FULL, SMS_IO_ERROR } SmsResult;

typedef struct {
    bool (*read)(uint32_t address, uint8_t *data, size_t size);
    bool (*program)(uint32_t address, const uint8_t *data, size_t size);
    bool (*erase)(uint32_t address);
} SmsIo;

/* The UI task owns the store and its write buffers. */
typedef struct {
    SmsIo io;
    bool preset_pending;
    unsigned preset_slot;
    uint8_t preset_sector[SMS_SECTOR_SIZE];
    bool draft_pending;
    uint32_t draft_address;
    uint8_t draft_record[SMS_RECORD_SIZE];
} SmsStore;

SmsResult sms_count(SmsStore *store, SmsFolder folder, unsigned *count);
SmsResult sms_read(SmsStore *store, SmsFolder folder, unsigned slot, uint8_t record[SMS_RECORD_SIZE]);
SmsResult sms_save_draft(SmsStore *store, const uint8_t record[SMS_RECORD_SIZE]);
SmsResult sms_delete_preset(SmsStore *store, unsigned slot);

#endif

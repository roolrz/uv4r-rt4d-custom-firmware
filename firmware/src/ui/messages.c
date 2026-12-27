#include "ui.h"

static SmsStore sms_store;

void messages_init(SmsIo io)
{
    sms_store.io = io;
    sms_store.preset_sector = ui_sector_buffer();
}

bool messages_pending(void)
{
    return sms_store.preset_pending || sms_store.draft_pending;
}

void load_sms_view(SmsView *view)
{
    if (sms_count(&sms_store, view->folder, &view->count) != SMS_OK) {
        view->notice = TR(STR_SMS_FLASH_READ_ERR);
        view->count = 0;
    }
    if (view->slot >= view->count) {
        view->slot = view->count ? view->count - 1u : 0;
    }
    if (view->count && sms_read(&sms_store, view->folder, view->slot, view->record) != SMS_OK) {
        view->notice = TR(STR_SMS_FLASH_READ_ERR);
        view->count = 0;
    }
}

bool handle_sms_key(SmsView *view, uint32_t pressed)
{
    if (sms_store.preset_pending || view->confirm_delete) {
        if (pressed & KEY_BACK) {
            view->confirm_delete = false;
            return !sms_store.preset_pending;
        } else if (pressed & KEY_MENU) {
            vfo_store_clear_pending();
            view->notice = sms_delete_preset(&sms_store, view->slot) == SMS_OK ?
                           TR(STR_SMS_PRESET_DELETED) : TR(STR_SMS_FLASH_WRITE_ERR);
            view->confirm_delete = false;
            if (!sms_store.preset_pending) {
                load_sms_view(view);
            }
        }
        return true;
    }
    if (sms_store.draft_pending) {
        if (pressed & KEY_BACK) {
            return false;
        }
        if (pressed & KEY_HASH) {
            view->notice = sms_save_draft(&sms_store, view->record) == SMS_OK ?
                           TR(STR_SMS_SAVED_DRAFT) : TR(STR_SMS_FLASH_WRITE_ERR);
        }
        return true;
    }
    if (pressed & KEY_BACK) {
        return false;
    }
    if (pressed & KEY_MENU) {
        view->folder = (view->folder + 1u) % SMS_FOLDER_COUNT;
        view->slot = 0;
        view->body_row = 0;
        view->notice = NULL;
        load_sms_view(view);
    } else if ((pressed & (KEY_UP | KEY_DOWN)) && view->count) {
        unsigned step = pressed & KEY_DOWN ? 1u : view->count - 1u;
        view->slot = (view->slot + step) % view->count;
        view->body_row = 0;
        view->notice = NULL;
        if (sms_read(&sms_store, view->folder, view->slot, view->record) != SMS_OK) {
            view->notice = TR(STR_SMS_FLASH_READ_ERR);
            view->count = 0;
        }
    } else if (view->count && (pressed & (KEY_SIDE1 | KEY_SIDE2))) {
        if ((pressed & KEY_SIDE1) && view->body_row) {
            --view->body_row;
        } else if ((pressed & KEY_SIDE2) && view->body_row < 8) {
            ++view->body_row;
        }
        view->notice = NULL;
    } else if (view->folder == SMS_PRESET && view->count) {
        if (pressed & KEY_STAR) {
            view->notice = NULL;
            view->confirm_delete = true;
        } else if (pressed & KEY_HASH) {
            SmsResult result = sms_save_draft(&sms_store, view->record);
            view->notice = result == SMS_OK ? TR(STR_SMS_SAVED_DRAFT) :
                           result == SMS_FULL ? TR(STR_SMS_DRAFTS_FULL) : TR(STR_SMS_FLASH_WRITE_ERR);
        }
    }
    return true;
}

void draw_sms(SmsView *view)
{
    const char *const names[] = {
        TR(STR_SMS_PRESETS), TR(STR_SMS_DRAFTS),
        TR(STR_SMS_INBOX), TR(STR_SMS_SENT)
    };
    Line line = {0};
    line_text(&line, names[view->folder]);
    if (view->count) {
        line_char(&line, ' ');
        line_number(&line, view->slot + 1u);
        line_char(&line, '/');
        line_number(&line, view->count);
    }
    draw_line(0, &line);
    lcd_rect(0, 15, 128, 1);

    const uint8_t *body = view->record + SMS_BODY_OFFSET;
    unsigned skip = view->body_row;
    unsigned row = 0;
    bool notice = view->notice || view->confirm_delete || sms_store.draft_pending || sms_store.preset_pending;
    for (unsigned at = 0; view->count && at < SMS_BODY_SIZE && body[at] && body[at] != 0xffu;) {
        unsigned width = body[at] >= 0x81u && body[at] <= 0xfeu &&
                         at + 1u < SMS_BODY_SIZE && body[at + 1u] >= 0x40u &&
                         body[at + 1u] <= 0xfeu && body[at + 1u] != 0x7fu ? 2u : 1u;
        if (line.length + width > 18u) {
            if (skip) {
                --skip;
                line = (Line){0};
            } else {
                draw_line(16u * (++row), &line);
                if (row == (notice ? 2u : 3u)) {
                    break;
                }
            }
        }
        while (width--) {
            line_char(&line, (char)body[at++]);
        }
    }
    if (line.length) {
        if (skip) {
            view->body_row -= skip;
        }
        draw_line(16u * (row + 1u), &line);
    }
    if (notice || !view->count) {
        lcd_text(2, 48, sms_store.draft_pending ? TR(STR_RETRY_DRAFT) :
                        sms_store.preset_pending ? TR(STR_RETRY_DELETE) :
                        view->confirm_delete ? TR(STR_CONFIRM_DELETE) :
                        view->notice ? view->notice : TR(STR_SMS_EMPTY));
    }
}

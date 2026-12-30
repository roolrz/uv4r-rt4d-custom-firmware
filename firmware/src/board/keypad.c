#include "keypad.h"

#include "board.h"

enum { COLUMN_SETTLE_US = 250 };

uint32_t keypad_scan(KeypadIo io)
{
    /* Four-dot MENU is the direct PF1 contact. Matrix columns follow the
       physical left-to-right order established on the connected radio. */
    static const uint32_t direct_keys[] = {KEY_MENU, KEY_SIDE1, KEY_SIDE2};
    static const uint32_t matrix_keys[4][4] = {
        {KEY_FUNCTION, KEY_UP, KEY_DOWN, KEY_BACK},
        {KEY_1, KEY_2, KEY_3, KEY_STAR},
        {KEY_4, KEY_5, KEY_6, KEY_0},
        {KEY_7, KEY_8, KEY_9, KEY_HASH},
    };
    uint8_t direct_rows = io.read_rows() & 7u;
    uint32_t keys = 0;
    for (unsigned row = 0; row < 3; ++row) {
        if (direct_rows & (1u << row)) {
            keys |= direct_keys[row];
        }
    }
    for (unsigned col = 0; col < 4; ++col) {
        io.drive_column(col, false);
        io.delay_us(COLUMN_SETTLE_US);
        uint8_t rows = io.read_rows() & ~direct_rows;
        for (unsigned row = 0; row < 4; ++row) {
            if (rows & (1u << row)) {
                keys |= matrix_keys[row][col];
            }
        }
        io.drive_column(col, true);
        io.delay_us(COLUMN_SETTLE_US);
    }

    uint8_t final_rows = io.read_rows() & 7u;
    /* PF1 is sampled with all columns released at both ends. If only
     * MENU was down and all direct contacts are now up, this is a release
     * sample. Marking it ambiguous would cancel the pending HOME tap.
     * task_input still requires a second matching sample. */
    if (keys == KEY_MENU && !final_rows) {
        return 0;
    }

    /* Keep rejecting chords and mid-scan presses that can look like
     * matrix contacts. PTT is independent. */
    if ((keys & (keys - 1u)) || final_rows != direct_rows) {
        keys |= KEY_AMBIGUOUS;
    }
    return keys;
}

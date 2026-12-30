#include "board.h"
#include "keypad.h"

#include <assert.h>
#include <stdio.h>

static uint8_t contacts[4];
static uint8_t direct;
static uint8_t next_direct;
static unsigned settles_before_change;
static uint8_t released_rows;
static int active_column = -1;
static uint32_t clock_us;
static uint32_t switched_at;
static uint32_t released_at;

static uint8_t read_rows(void)
{
    uint8_t rows = direct;
    if (active_column >= 0 && clock_us - switched_at >= 40u) {
        rows |= contacts[active_column];
    }
    if (clock_us - released_at < 180u) {
        rows |= released_rows;
    }
    return rows;
}

static void drive_column(unsigned column, bool released)
{
    if (released) {
        assert(active_column == (int)column);
        active_column = -1;
        released_rows = contacts[column];
        released_at = clock_us;
    } else {
        assert(active_column < 0);
        active_column = (int)column;
        switched_at = clock_us;
    }
}

static void delay_us(uint32_t us)
{
    clock_us += us;
    if (settles_before_change && !--settles_before_change)
        direct = next_direct;
}

static uint32_t transition(KeypadIo io, uint8_t from, uint8_t to, unsigned step)
{
    direct = from;
    next_direct = to;
    settles_before_change = step;
    uint32_t result = keypad_scan(io);
    assert(!settles_before_change && active_column == -1);
    return result;
}

int main(void)
{
    const KeypadIo io = {read_rows, drive_column, delay_us};
    static const uint32_t expected[4][4] = {
        {KEY_FUNCTION, KEY_UP, KEY_DOWN, KEY_BACK},
        {KEY_1, KEY_2, KEY_3, KEY_STAR},
        {KEY_4, KEY_5, KEY_6, KEY_0},
        {KEY_7, KEY_8, KEY_9, KEY_HASH},
    };
    for (unsigned col = 0; col < 4; ++col) {
        for (unsigned row = 0; row < 4; ++row) {
            contacts[col] = 1u << row;
            assert(keypad_scan(io) == expected[row][col]);
            assert(keypad_scan(io) == expected[row][col]);
            contacts[col] = 0;
            assert(keypad_scan(io) == 0);
        }
    }
    direct = 1;
    assert(keypad_scan(io) == KEY_MENU);
    for (unsigned step = 1; step <= 8; ++step) {
        assert(transition(io, 1, 0, step) == 0);
        /* A closing PF1 contact can otherwise masquerade as a matrix key. */
        assert(transition(io, 0, 1, step) & KEY_AMBIGUOUS);
        assert(keypad_scan(io) == KEY_MENU);
        assert(transition(io, 1, 2, step) & KEY_AMBIGUOUS);
        assert(transition(io, 3, 0, step) & KEY_AMBIGUOUS);
        contacts[0] = 2;
        assert(transition(io, 1, 0, step) == (KEY_MENU | KEY_1 | KEY_AMBIGUOUS));
        contacts[0] = 0;
    }
    direct = 2;
    assert(keypad_scan(io) == KEY_SIDE1);
    direct = 4;
    assert(keypad_scan(io) == KEY_SIDE2);
    direct = 0;
    contacts[0] = contacts[1] = 1;
    assert(keypad_scan(io) == (KEY_FUNCTION | KEY_UP | KEY_AMBIGUOUS));
    contacts[0] = contacts[1] = 0;
    contacts[2] = contacts[3] = 1;
    assert(keypad_scan(io) == (KEY_DOWN | KEY_BACK | KEY_AMBIGUOUS));
    puts("Keypad settles between columns and rejects ambiguous panel events");
}

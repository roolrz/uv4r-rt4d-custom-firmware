#include "console.h"

void console_input_lost(Console *console)
{
    console->discard = true;
    console->skip_lf = false;
}

ConsoleEvent console_receive(Console *console, uint8_t byte)
{
    bool skip_lf = console->skip_lf;
    console->skip_lf = false;
    if (skip_lf && byte == '\n') {
        return CONSOLE_WAIT;
    }
    if (byte == '\r' || byte == '\n') {
        console->line[console->used] = '\0';
        console->used = 0;
        console->skip_lf = byte == '\r';
        bool discard = console->discard;
        console->discard = false;
        return discard ? CONSOLE_BAD_LINE : CONSOLE_LINE;
    }
    if (console->discard) {
        return CONSOLE_WAIT;
    }
    if (byte == 3 || byte == 21) {
        console->used = 0;
        return CONSOLE_CANCEL;
    }
    if (byte == '\b' || byte == 127) {
        if (console->used) {
            --console->used;
        }
    } else if ((byte != '\t' && (byte < ' ' || byte > '~')) || console->used + 1 >= sizeof console->line) {
        console_input_lost(console);
    } else {
        console->line[console->used++] = (char)byte;
    }
    return CONSOLE_WAIT;
}

size_t console_split(char *line, char *args[], size_t count)
{
    size_t used = 0;
    while (*line) {
        if (*line == ' ' || *line == '\t') {
            *line++ = '\0';
            continue;
        }
        if (used == count) {
            return count + 1;
        }
        args[used++] = line;
        while (*line && *line != ' ' && *line != '\t') {
            ++line;
        }
    }
    return used;
}

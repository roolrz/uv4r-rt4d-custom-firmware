#ifndef RADIO_CONSOLE_H
#define RADIO_CONSOLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char line[100];
    size_t used;
    bool hf_live;
    bool discard;
    bool skip_lf;
} Console;

typedef enum { CONSOLE_WAIT, CONSOLE_LINE, CONSOLE_BAD_LINE, CONSOLE_CANCEL } ConsoleEvent;

void console_input_lost(Console *console);
ConsoleEvent console_receive(Console *console, uint8_t byte);
size_t console_split(char *line, char *args[], size_t count);

#endif

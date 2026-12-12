#include "commands.h"

/* The outer dispatcher has already checked the checksum and admission flags.
 * Calls stay observable without running any of the device-specific handlers. */
enum Form { IGNORE, PACKET, CONSTANT, PACKET_CONST, NO_ARGS, NOTIFY };
typedef struct {
    enum Form form;
    uintptr_t function, argument;
} Route;
static const Route routes[256] = {
#include "commands.inc"
};

void dispatch_standard(uint8_t *packet, CommandFlags *flags, CommandCall call)
{
    unsigned cmd = packet[1];
    switch (cmd) {
    case 1: flags->started = 1; break;
    case 0x12: flags->option = 0; break;
    case 0x2b: flags->option = 1; break;
    case 0x2e:
    case 0x30:
        if (flags->started) {
            call(0x29510, cmd, 0);
            return;
        }
        break;
    case 0x3e:
        if (!flags->busy) {
            call(0x29510, cmd, 1);
            call(0x33844, 0, 0);
        }
        return;
    }
    const Route *r = &routes[cmd];
    switch (r->form) {
    case PACKET: call(r->function, (uintptr_t)packet, 0); break;
    case PACKET_CONST: call(r->function, (uintptr_t)packet, r->argument); break;
    case CONSTANT: call(r->function, r->argument, 0); break;
    case NO_ARGS: call(r->function, 0, 0); break;
    default: break;
    }
}

#ifndef PACKET_STORE_H
#define PACKET_STORE_H
#include "packet.h"

/* Web CPS v1, last 128 bytes of the primary settings sector. */
enum { PACKET_STORE_ADDRESS = 0x2f80, PACKET_STORE_SIZE = 128 };
bool packet_store_decode(PacketConfig *config, const uint8_t data[PACKET_STORE_SIZE]);
/* UV4M v1 precedes UV4X. Slot 0 is the low bit of byte 0. */
enum { MDC_MAP_BYTES = 128, MDC_STORE_SIZE = 6 + MDC_MAP_BYTES + 2,
       MDC_STORE_ADDRESS = PACKET_STORE_ADDRESS - MDC_STORE_SIZE };
typedef struct { uint8_t bits[MDC_MAP_BYTES]; } MdcMap;
bool mdc_map_decode(MdcMap *map, const uint8_t data[MDC_STORE_SIZE]);
bool mdc_map_enabled(const MdcMap *map, unsigned slot);
/* Optional AX.25 path, packed channel modes and append-only panel edits. */
enum { PATH_ADDRESS=0x2400, PATH_SIZE=32, MODES_ADDRESS=PATH_ADDRESS+PATH_SIZE,
       MODES_BYTES=512, MODES_LOG=6+MODES_BYTES+2, MODES_SIZE=0x2800-MODES_ADDRESS };
typedef struct { uint8_t bits[MODES_BYTES]; unsigned next; } PacketModes;
bool packet_path_decode(PacketConfig *config, const uint8_t *data);
bool packet_modes_decode(PacketModes *m, const uint8_t *data);
PacketMode packet_mode(const PacketModes *m, const MdcMap *legacy, unsigned slot);
void packet_mode_set(PacketModes *m, unsigned slot, PacketMode mode);
void packet_mode_record(uint8_t bytes[4], unsigned slot, PacketMode mode);
#endif

#ifndef FM100_FRAME_FORMAT_H
#define FM100_FRAME_FORMAT_H

/* Standard UART frames store the big-endian payload length at bytes 6..7. */
#define AT_FRAME_START 0x68
#define AT_FRAME_END 0x10
#define AT_HEADER_BYTES 8
#define AT_FRAME_OVERHEAD (AT_HEADER_BYTES + 1)
#define AT_RX_FRAME_LIMIT 1024
#define AT_RX_TIMEOUT_TICKS 200
#define AT_PENDING_LIMIT 90

/* Wrapped frames have a doubled marker and a little-endian length at 2..3. */
#define WRAP_MARKER 0x5f
#define WRAP_END_FIRST 0x55
#define WRAP_END_LAST 0xaa
#define WRAP_HEADER_BYTES 4
#define WRAP_OVERHEAD (WRAP_HEADER_BYTES + 2)

/* Native queue messages use bytes 6..7 for the ID and 8..9 for length.
 * Payload starts at byte 10. Two trailing bytes count towards dispatch size. */
#define QUEUE_HEADER_BYTES 10
#define QUEUE_OVERHEAD (QUEUE_HEADER_BYTES + 2)
#define QUEUE_TYPE_REQUEST 2
#define QUEUE_ENDPOINT_SP 0x300
#define QUEUE_ENDPOINT_AT 0x400
#define QUEUE_ENDPOINT_ANALOG 0x700
#define QUEUE_ENDPOINT_DIGITAL 0x900

/* SP dispatch IDs shared by AT, APP and deferred session requests. */
#define MSG_ANALOG_CALL 0x1000
#define MSG_DIGITAL_CALL 0x1001
#define MSG_RELEASE_CALL 0x1002
#define MSG_LINK_REQUEST 0x1004
#define MSG_CHANNEL_POWER 0x1112
#define MSG_SCAN_REQUEST 0x111d
#define MSG_SCAN_CALL 0x111f
#define MSG_CHANNEL_CHANGE 0x1111
#define MSG_CHANNEL_PERMISSION 0x111b
#define MSG_POWER_SAVE 0x127b
#define MSG_MONITOR 0x12dc
#define MSG_SERIAL_CLOSE 0x12ee

#endif

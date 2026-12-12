#ifndef FM100_RX_MAP_H
#define FM100_RX_MAP_H

/* FM100B 1.2.0.32 guest addresses. Callers retain their original signedness
 * and volatile access widths, including the shared 16-bit write cursor. */
#define RX_CAPTURE_PTR      0x422c70
#define RX_SAMPLES_PTR      0x411c00
#define RX_READING_HALF     0x411bff
#define RX_READY_HALF       0x411c19
#define RX_LAST_TICK        0x411c1c
#define RX_TIMESTAMPS       0x411c20
#define RX_SEMAPHORE        0x4224cc
#define RX_MODE             0x4176ac
#define RX_ENABLE           0x422c4e
#define RX_READ_CURSOR      0x419fc8
#define RX_WRITE_CURSOR     0x419fca
#define RX_READY_CURSOR     0x422c28
#define RX_SLOT_INDEX       0x411c04
#define RX_SLOT_ACTIONS     0x411c08
#define RX_ALLOC_ERROR_TEXT 0xd23b8
#define RX_FIR17_STATE      0x41803c
#define RX_FIR65_STATE      0x4188b0
#define RX_FILTER_RING      0x418ee8
#define RX_FILTER_MODE      0x4176c2
#define RX_FILTER_INVERT    0x41765e
#define RX_FIR17_TAPS       0x401044
#define RX_FIR65_TAPS       0xd287c

#endif

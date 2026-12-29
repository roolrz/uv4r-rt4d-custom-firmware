#ifndef RADIO_UART_RX_H
#define RADIO_UART_RX_H

#include "board.h"

void uart_service_rx_reset(void);
void uart_bridge_set(BoardBridgeMode mode);

#endif

#include "uart_rx.h"
#include "hf_transfer.h"
#include <at32f423.h>

enum { UART_BUFFER_SIZE = 1024 };
static uint8_t received[UART_BUFFER_SIZE];
static volatile uint32_t rx_write;
static volatile uint32_t rx_read;
static volatile uint32_t rx_dropped;
static volatile BoardUartStats rx_stats;
enum { SERVICE_UART_BUFFER_SIZE = 2048 };
static uint8_t service_received[SERVICE_UART_BUFFER_SIZE];
static volatile uint32_t service_rx_write;
static volatile uint32_t service_rx_read;
static volatile uint32_t service_rx_dropped;
static volatile BoardUartStats service_stats;

void uart_service_rx_reset(void)
{
    service_rx_read = 0;
    service_rx_write = 0;
    service_rx_dropped = 0;
    service_stats = (BoardUartStats){0};
}

bool board_hf_read(uint8_t *byte)
{
    uint32_t position = rx_read;
    if (position == rx_write) {
        return false;
    }
    __DMB();
    *byte = received[position & (UART_BUFFER_SIZE - 1u)];
    __DMB();
    rx_read = position + 1;
    return true;
}

BoardUartStats board_hf_uart_stats(void)
{
    BoardUartStats stats;
    uint32_t before;
    do {
        before = rx_dropped;
        stats = rx_stats;
    } while (before != rx_dropped);
    return stats;
}

uint32_t board_hf_dropped(void)
{
    return rx_dropped;
}

void board_hf_flush(void)
{
    rx_read = rx_write;
}

/* The two UART IRQs have identical preemption priority. Only their handlers
 * consume these rings during raw mode. TDBE drains the backlog without
 * blocking the receive interrupt for the duration of another character. */
static volatile BoardBridgeMode bridge_mode;

static volatile bool waiting_for_host;
static HfTransfer transfer;

BoardBridgePhase board_bridge_phase(void)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    BoardBridgePhase phase = transfer.phase;
    __set_PRIMASK(mask);
    return phase;
}

bool board_bridge_close(uint32_t host_count, BoardBridgePhase phase)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    bool quiet = service_rx_write == host_count && transfer.phase == phase &&
                 service_rx_read == service_rx_write && rx_read == rx_write &&
                 !(USART6->sts & USART_RDBF_FLAG);
    if (quiet) uart_bridge_set(BRIDGE_OFF);
    __set_PRIMASK(mask);
    return quiet;
}

void uart_bridge_set(BoardBridgeMode mode)
{
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    usart_interrupt_enable(USART3, USART_TDBE_INT, FALSE);
    usart_interrupt_enable(USART6, USART_TDBE_INT, FALSE);
    if (mode != BRIDGE_DUPLEX) board_service_rx_flush();
    board_hf_flush();
    transfer = (HfTransfer){0};
    bridge_mode = mode;
    waiting_for_host = mode == BRIDGE_DUPLEX;
    /* A fast host may already have responded to the last banner byte. */
    if (waiting_for_host && service_rx_read != service_rx_write)
        usart_interrupt_enable(USART3, USART_TDBE_INT, TRUE);
    __set_PRIMASK(mask);
}

static void bridge_pump(void)
{
    if (bridge_mode == BRIDGE_OFF) return;
    /* The PC can reopen the port at leisure. Only its first byte starts
     * the loader window. Leave that byte in the queue for normal TX. */
    if (waiting_for_host) {
        if (service_rx_read == service_rx_write) {
            board_hf_flush();
            return;
        }
        waiting_for_host = false;
        board_hf_power(true);
    }
    uint8_t byte;
    if ((USART6->sts & USART_TDBE_FLAG) && board_hf_read(&byte)) {
        if (bridge_mode == BRIDGE_DUPLEX) hf_transfer_modem(&transfer, byte);
        USART6->dt = byte;
    }
    usart_interrupt_enable(USART6, USART_TDBE_INT, rx_read != rx_write ? TRUE : FALSE);
    if (bridge_mode == BRIDGE_DUPLEX) {
        if ((USART3->sts & USART_TDBE_FLAG) && board_service_uart_read(&byte)) {
            hf_transfer_host(&transfer, byte);
            USART3->dt = byte;
        }
        usart_interrupt_enable(USART3, USART_TDBE_INT,
                               service_rx_read != service_rx_write ? TRUE : FALSE);
    }
#ifndef HF_BRIDGE_LAB
    else {
        board_service_rx_flush();
    }
#endif
    /* Lab RX leaves host bytes for the UI's stop command only. */
}

void USART3_IRQHandler(void)
{
    uint32_t status = USART3->sts;
    uint32_t errors = USART_PERR_FLAG | USART_FERR_FLAG | USART_NERR_FLAG | USART_ROERR_FLAG;
    if (status & (USART_RDBF_FLAG | errors)) {
        uint8_t byte = (uint8_t)usart_data_receive(USART3);
        uint32_t position = rx_write;
        uint32_t used = position - rx_read;
        if (status & errors) {
            /* Several flags can belong to the same discarded receive event. */
            if (status & USART_ROERR_FLAG) ++rx_stats.overrun;
            if (status & USART_FERR_FLAG) ++rx_stats.framing;
            if (status & USART_NERR_FLAG) ++rx_stats.noise;
            if (status & USART_PERR_FLAG) ++rx_stats.parity;
            ++rx_dropped;
        } else if (used >= UART_BUFFER_SIZE) {
            ++rx_stats.full;
            ++rx_dropped;
        } else {
            if (used + 1u > rx_stats.peak) {
                rx_stats.peak = used + 1u;
            }
            received[position & (UART_BUFFER_SIZE - 1u)] = byte;
            __DMB();
            rx_write = position + 1;
        }
    }
    bridge_pump();
}

bool board_service_uart_read(uint8_t *byte)
{
    uint32_t read = service_rx_read;
    if (read == service_rx_write) {
        return false;
    }
    __DMB();
    *byte = service_received[read & (SERVICE_UART_BUFFER_SIZE - 1u)];
    __DMB();
    service_rx_read = read + 1;
    return true;
}

uint32_t board_service_rx_dropped(void)
{
    return service_rx_dropped;
}

uint32_t board_service_rx_count(void)
{
    return service_rx_write;
}

BoardUartStats board_service_uart_stats(void)
{
    return service_stats;
}

void board_service_rx_flush(void)
{
    service_rx_read = service_rx_write;
}

void USART6_IRQHandler(void)
{
    uint32_t status = USART6->sts;
    uint32_t errors = USART_PERR_FLAG | USART_FERR_FLAG | USART_NERR_FLAG | USART_ROERR_FLAG;
    if (status & (USART_RDBF_FLAG | errors)) {
        uint8_t byte = (uint8_t)usart_data_receive(USART6);
        uint32_t write = service_rx_write;
        uint32_t used = write - service_rx_read;
        if (!(status & errors) && used < SERVICE_UART_BUFFER_SIZE) {
            if (used + 1u > service_stats.peak) service_stats.peak = used + 1u;
            service_received[write & (SERVICE_UART_BUFFER_SIZE - 1u)] = byte;
            __DMB();
            service_rx_write = write + 1;
        } else {
            if (status & USART_ROERR_FLAG) ++service_stats.overrun;
            if (status & USART_FERR_FLAG) ++service_stats.framing;
            if (status & USART_NERR_FLAG) ++service_stats.noise;
            if (status & USART_PERR_FLAG) ++service_stats.parity;
            if (!(status & errors)) ++service_stats.full;
            if (bridge_mode == BRIDGE_DUPLEX) {
                transfer = (HfTransfer){.phase = BRIDGE_TRANSFER, .unknown = true};
            }
            ++service_rx_dropped;
        }
    }
    bridge_pump();
}

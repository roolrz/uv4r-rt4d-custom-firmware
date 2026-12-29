#include "uart_rx.h"
#include "at32f423.h"
#include <stdio.h>
#include <string.h>

TestUart host, modem;
uint32_t masked;
static unsigned power_ons;

void board_hf_power(bool enabled)
{
    assert(enabled);
    ++power_ons;
    board_hf_flush();
}

static void inject(TestUart *u, uint8_t byte)
{
    u->sts |= USART_RDBF_FLAG;
    u->rx = byte;
    if (u == USART6) USART6_IRQHandler();
    else USART3_IRQHandler();
}

static void send_bytes(TestUart *u, const uint8_t *data, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        inject(u, data[i]);
        assert((u == USART6 ? modem.dt : host.dt) == data[i]);
    }
}

static void test_flash_completion(void)
{
    static const uint8_t connect[] = {1, 0xe0, 0xfc, 1, 0};
    static const uint8_t erase[13] = {1, 0xe0, 0xfc, 0xff, 0xf4, 6, 0, 15};
    static const uint8_t verify[] = {1, 0xe0, 0xfc, 9, 16, 0, 16, 1, 0, 255, 95, 24, 0};
    static const uint8_t crc[] = {4, 14, 8, 1, 0xe0, 0xfc, 16, 2, 3, 4, 5};
    uint8_t block[4108] = {1, 0xe0, 0xfc, 255, 244, 5, 16, 7};
    host.sts = modem.sts = USART_TDBE_FLAG;
    uart_bridge_set(BRIDGE_DUPLEX);
    assert(board_bridge_phase() == BRIDGE_WAITING);
    send_bytes(USART6, connect, sizeof connect);
    send_bytes(USART6, connect, sizeof connect);
    assert(board_bridge_phase() == BRIDGE_CONNECT);
    uint32_t count = board_service_rx_count();
    send_bytes(USART6, erase, sizeof erase);
    assert(!board_bridge_close(count, BRIDGE_CONNECT));
    assert(board_bridge_phase() == BRIDGE_TRANSFER);
    memcpy(block + sizeof block - sizeof verify, verify, sizeof verify);
    send_bytes(USART6, block, sizeof block);
    send_bytes(USART3, crc, sizeof crc);
    assert(board_bridge_phase() == BRIDGE_TRANSFER);
    send_bytes(USART6, verify, sizeof verify);
    send_bytes(USART3, crc, sizeof crc - 1);
    assert(board_bridge_phase() == BRIDGE_TRANSFER);
    inject(USART3, crc[sizeof crc - 1]);
    assert(board_bridge_phase() == BRIDGE_CRC_REPLY);
    assert(board_bridge_close(board_service_rx_count(), BRIDGE_CRC_REPLY));
    assert(board_bridge_phase() == BRIDGE_WAITING);
    uart_bridge_set(BRIDGE_DUPLEX);
    inject(USART6, 0x42);
    send_bytes(USART6, verify, sizeof verify);
    send_bytes(USART3, crc, sizeof crc);
    assert(board_bridge_phase() == BRIDGE_TRANSFER);
    uart_bridge_set(BRIDGE_OFF);
}

int main(void)
{
    uint8_t data[4108], byte;
    for (unsigned i = 0; i < sizeof data; ++i) data[i] = (uint8_t)i;
    memcpy(data, "\001\340\374\001\000exit\r\003\025", 12);
    uart_service_rx_reset();
    uart_bridge_set(BRIDGE_DUPLEX);
    inject(USART3, 0x99);
    assert(!power_ons && !host.irq);
    /* Stall each transmitter for 173 characters at a time. Both rings
     * must wrap and drain on TX interrupts even with no more arrivals. */
    for (unsigned first = 0; first < sizeof data; ) {
        unsigned end = first + 173;
        if (end > sizeof data) end = sizeof data;
        for (unsigned i = first; i < end; ++i) {
            inject(USART6, data[i]);
            inject(USART3, ~data[i]);
        }
        assert(power_ons == 1 && host.irq && modem.irq);
        host.sts = modem.sts = USART_TDBE_FLAG;
        while (first < end) {
            assert(host.irq && modem.irq);
            USART3_IRQHandler();
            assert(modem.dt == data[first] && host.dt == (uint8_t)~data[first]);
            ++first;
        }
        assert(!host.irq && !modem.irq);
        host.sts = modem.sts = 0;
    }
    assert(!board_hf_dropped() && !board_service_rx_dropped());
    assert(board_service_rx_count() == sizeof data);
    uart_bridge_set(BRIDGE_OFF);
    inject(USART6, 0x01);
    uart_bridge_set(BRIDGE_DUPLEX);
    assert(modem.irq && !masked);
    modem.sts = USART_TDBE_FLAG;
    USART3_IRQHandler();
    assert(modem.dt == 1 && power_ons == 2);
    uart_bridge_set(BRIDGE_RX);
    host.sts = USART_TDBE_FLAG;
    for (unsigned i = 0; i < sizeof data; ++i) {
        inject(USART6, data[i]);
#ifdef HF_BRIDGE_LAB
        assert(board_service_uart_read(&byte) && byte == data[i]);
#endif
        inject(USART3, data[i]);
        assert(host.dt == data[i] && modem.dt == 1);
    }
    assert(!board_service_uart_read(&byte) && !board_service_rx_dropped());
    masked = 1;
    uart_bridge_set(BRIDGE_OFF);
    assert(masked && !host.irq && !modem.irq);
    inject(USART6, 12);
    inject(USART3, 34);
    assert(board_service_uart_read(&byte) && byte == 12);
    assert(board_hf_read(&byte) && byte == 34);
    masked = 0;
    test_flash_completion();
    puts("HF UART duplex, FIFO wrap, deferred power, RX isolation, CRC completion and handoff OK");
}

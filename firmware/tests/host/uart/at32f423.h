#ifndef TEST_AT32_UART_H
#define TEST_AT32_UART_H
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

enum {
    USART_RDBF_FLAG = 1, USART_TDBE_FLAG = 2, USART_PERR_FLAG = 4, USART_FERR_FLAG = 8,
    USART_NERR_FLAG = 16, USART_ROERR_FLAG = 32, USART_TDBE_INT = 64, TRUE = 1, FALSE = 0
};
typedef struct { uint32_t sts, dt, rx; bool irq; } TestUart;
extern TestUart host, modem;
#define USART6 (&host)
#define USART3 (&modem)
#define __DMB() ((void)0)
extern uint32_t masked;
static inline uint32_t __get_PRIMASK(void) { return masked; }
static inline void __disable_irq(void) { masked = 1; }
static inline void __set_PRIMASK(uint32_t value) { masked = value; }
static inline uint32_t usart_data_receive(TestUart *u)
{
    u->sts &= USART_TDBE_FLAG;
    return u->rx;
}
static inline void usart_interrupt_enable(TestUart *u, int type, int enable)
{
    assert(type == USART_TDBE_INT);
    u->irq = enable;
}
void USART3_IRQHandler(void);
void USART6_IRQHandler(void);
#endif

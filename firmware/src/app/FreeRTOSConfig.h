#ifndef RADIO_FREERTOS_CONFIG_H
#define RADIO_FREERTOS_CONFIG_H

#include <stdint.h>

extern unsigned int system_core_clock;
void radio_panic(void) __attribute__((noreturn));

#define configCPU_CLOCK_HZ                    (system_core_clock)
#define configTICK_RATE_HZ                    1000
#define configUSE_PREEMPTION                 1
#define configUSE_TIME_SLICING               1
#define configMAX_PRIORITIES                 5
#define configMINIMAL_STACK_SIZE             128
#define configMAX_TASK_NAME_LEN              12
#define configTICK_TYPE_WIDTH_IN_BITS        TICK_TYPE_WIDTH_32_BITS
#define configSUPPORT_STATIC_ALLOCATION      1
#define configSUPPORT_DYNAMIC_ALLOCATION     0
#define configKERNEL_PROVIDED_STATIC_MEMORY  1
#define configUSE_IDLE_HOOK                  0
#define configUSE_TICK_HOOK                  0
#define configUSE_TIMERS                     0
#define configUSE_MUTEXES                    0
#define configUSE_COUNTING_SEMAPHORES        0
#define configCHECK_FOR_STACK_OVERFLOW       2
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 1
#define configPRIO_BITS                      4
#define configKERNEL_INTERRUPT_PRIORITY      (15 << (8 - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY (5 << (8 - configPRIO_BITS))
#define configASSERT(condition)              do { if (!(condition)) radio_panic(); } while (0)
#define INCLUDE_vTaskDelay                   1
#define INCLUDE_xTaskDelayUntil              1

#endif

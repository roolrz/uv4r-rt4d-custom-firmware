.syntax unified
.cpu cortex-m4
.thumb

.section .isr_vector,"a",%progbits
.align 9
.global radio_vectors
radio_vectors:
    .word __stack_top, Reset_Handler
    .rept 5
    .word Default_Handler
    .endr
    .word 0, 0, 0, 0
    .word vPortSVCHandler, Default_Handler, 0, xPortPendSVHandler, xPortSysTickHandler
    .rept 39
    .word Default_Handler
    .endr
    .word USART3_IRQHandler
    .rept 15
    .word Default_Handler
    .endr
    .word TMR7_GLOBAL_IRQHandler
    .rept 15
    .word Default_Handler
    .endr
    .word USART6_IRQHandler
    .rept 32
    .word Default_Handler
    .endr

.section .text.Reset_Handler,"ax",%progbits
.global Reset_Handler
.thumb_func
Reset_Handler:
    cpsid i
    ldr r0, =__stack_top
    msr msp, r0
    movs r0, #0
    msr control, r0
    msr basepri, r0
    isb
    ldr r1, =0xE000E010
    str r0, [r1]             /* Stop any tick left by the loader. */
    ldr r1, =0xE000ED04
    ldr r2, =0x0A000000      /* Clear pending SysTick and PendSV. */
    str r2, [r1]
    ldr r1, =0xE000ED08
    ldr r2, =radio_vectors
    str r2, [r1]
    ldr r1, =0xE000ED88
    ldr r2, [r1]
    orr r2, r2, #0x00F00000
    str r2, [r1]
    dsb
    isb

    /* Disable and clear all implemented external IRQ banks. */
    ldr r1, =0xE000E004
    ldr r1, [r1]
    and r1, r1, #15
    ldr r2, =0xE000E180
    ldr r3, =0xE000E280
    movs r0, #0
    mvns r0, r0
1:  str r0, [r2], #4
    str r0, [r3], #4
    subs r1, r1, #1
    bpl 1b

    ldr r0, =__data_load
    ldr r1, =__data_start
    ldr r2, =__data_end
2:  cmp r1, r2
    bhs 3f
    ldr r3, [r0], #4
    str r3, [r1], #4
    b 2b
3:  ldr r1, =__bss_start
    ldr r2, =__bss_end
    movs r3, #0
4:  cmp r1, r2
    bhs 5f
    str r3, [r1], #4
    b 4b
5:  bl main
    b Default_Handler

.section .text.Default_Handler,"ax",%progbits
.thumb_func
Default_Handler:
    cpsid i
    b .
.weak TMR7_GLOBAL_IRQHandler
.thumb_set TMR7_GLOBAL_IRQHandler, Default_Handler
.weak USART3_IRQHandler
.thumb_set USART3_IRQHandler, Default_Handler
.weak USART6_IRQHandler
.thumb_set USART6_IRQHandler, Default_Handler

.syntax unified
.cpu cortex-m4
.thumb

.section .vectors,"a",%progbits
vectors:
    .word __stack_top, Reset_Handler, fatal, read_fault
    .word read_fault, read_fault, fatal, 0, 0, 0, 0, fatal, fatal, 0, fatal, fatal
    /* Keep the full application vector span for the AT32F423 external IRQs. */
    .rept 104
    .word fatal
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
    isb
    ldr r1, =0xe000e010
    str r0, [r1]
    ldr r1, =0xe000ed08
    ldr r2, =vectors
    str r2, [r1]
    dsb
    isb
    ldr r1, =__bss_start
    ldr r2, =__bss_end
1:  cmp r1, r2
    bhs 2f
    str r0, [r1], #4
    b 1b
2:  bl main
    b fatal

.global load_byte
.thumb_func
load_byte:
load_instruction:
    ldrb r0, [r0]
    bx lr
load_failed:
    movs r0, #0
    mvns r0, r0
    bx lr

.thumb_func
read_fault:
    mrs r0, msp
    ldr r1, [r0, #24]
    ldr r2, =load_instruction
    cmp r1, r2
    bne fatal
    ldr r2, =load_failed
    str r2, [r0, #24]
    ldr r0, =0xe000ed28
    ldr r1, [r0]
    str r1, [r0]
    ldr r1, [r0, #4]
    str r1, [r0, #4]
    bx lr

.thumb_func
fatal:
    b fatal

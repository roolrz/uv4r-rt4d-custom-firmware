.syntax unified
.arm
.section .vectors,"ax",%progbits
.global vectors
vectors:
    @ Supervisor mode. UART and flash use polling with IRQ and FIQ masked.
    msr cpsr_c, #0xd3
    ldr sp, =__stack_top
    b dump
    .ltorg

.syntax unified
.arm
.section .text,"ax",%progbits
.global vectors
vectors:
    b reset
    .rept 7
    ldr pc, [pc, #20]
    .endr
    .word trap_undef, trap_swi, trap_prefetch, trap_data
    .word trap_reserved, trap_irq, trap_fiq, 0xdeadbeef

@ All modes except user have a banked SP. Abort and undefined share a stack.
.macro init_mode mode, top, size, pattern
    mrs r0, cpsr
    bic r0, r0, #31
    orr r0, r0, #\mode
    msr cpsr_c, r0
    ldr r1, \top
    ldr r0, \size
    sub r0, r1, r0
    mov sp, r1
    ldr r2, \pattern
1:  cmp r0, r1
    strlt r2, [r0]
    addlt r0, r0, #4
    blt 1b
.endm

reset:
    mrs r0, cpsr
    orr r0, r0, #0xc0
    msr cpsr_c, r0
    init_mode 0x1f, sys_top, sys_bytes, sys_fill
    init_mode 0x17, fault_top, fault_bytes, fault_fill
    init_mode 0x1b, fault_top, fault_bytes, fault_fill
    init_mode 0x12, irq_top, irq_bytes, irq_fill
    init_mode 0x11, fiq_top, fiq_bytes, fiq_fill
    .irp reg,r8,r9,r10,r11,r12
    mov \reg, #0
    .endr
    init_mode 0x13, svc_top, svc_bytes, svc_fill
    bl copy_data
    bl clear_bss
    .irp reg,r0,r1,r2,r3,r4,r5,r6,r7,r8,r9,r10,r11,r12
    mov \reg, #0
    .endr
    ldr pc, entry
entry:
    .word system_entry

copy_data:
    ldr r0, data_load
    ldr r1, data_begin
    ldr r2, data_limit
1:  cmp r1, r2
    ldrlo r4, [r0], #4
    strlo r4, [r1], #4
    blo 1b
    bx lr

clear_bss:
    ldr r0, bss_begin
    ldr r1, bss_limit
    mov r3, r1
    mov r4, r0
    mov r2, #0
1:  cmp r4, r3
    strlo r2, [r4], #4
    blo 1b
    bx lr

ENTRY(Reset_Handler)

MEMORY
{
    FLASH (rx) : ORIGIN = 0x08002800, LENGTH = 246K
    SRAM (rwx) : ORIGIN = 0x20000800, LENGTH = 46K
}

/* The radio Bootloader requires an aligned initial MSP strictly below the SRAM end. */
__stack_top = ORIGIN(SRAM) + LENGTH(SRAM) - 8;
__stack_limit = __stack_top - 2048;

SECTIONS
{
    .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
    .text : { *(.text*) *(.rodata*) } > FLASH
    .ARM.exidx : { *(.ARM.exidx*) } > FLASH
    .data :
    {
        . = ALIGN(4);
        __data_start = .;
        *(.data*)
        . = ALIGN(4);
        __data_end = .;
    } > SRAM AT > FLASH
    __data_load = LOADADDR(.data);
    .bss (NOLOAD) :
    {
        . = ALIGN(4);
        __bss_start = .;
        *(.bss*) *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > SRAM
    ASSERT(__bss_end <= __stack_limit, "static RAM overlaps the interrupt stack")
}

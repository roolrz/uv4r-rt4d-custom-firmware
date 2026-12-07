ENTRY(Reset_Handler)

MEMORY
{
    SLOT (rx) : ORIGIN = 0x08002800, LENGTH = 2K
    SRAM (rw) : ORIGIN = 0x20000800, LENGTH = 46K
}

/* Use the initial stack address in the factory application's vector table. */
__stack_top = 0x2000AE48;

PHDRS { application PT_LOAD FLAGS(5); }

SECTIONS
{
    .vectors : { KEEP(*(.vectors)) } > SLOT :application
    .text : { *(.text*) *(.rodata*) } > SLOT :application
    .data : { *(.data*) } > SRAM :NONE
    .bss (NOLOAD) :
    {
        . = ALIGN(4);
        __bss_start = .;
        *(.bss*) *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > SRAM :NONE
    ASSERT(SIZEOF(.data) == 0, "The dumper startup does not copy initialized data")
    ASSERT(SIZEOF(.vectors) == 0x1E0, "The app must include all interrupt vectors")
    ASSERT(__bss_end <= __stack_top - 1024, "The dumper needs a separate stack")
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) }
}

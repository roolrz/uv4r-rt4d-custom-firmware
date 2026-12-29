/* ARM execution address in the application mapping, not a NOR byte offset. */
OUTPUT_ARCH(arm)
ENTRY(vectors)
SECTIONS {
    .reader 0x10600 : {
        KEEP(*(.vectors))
        *(.text*) *(.rodata*)
        . = ALIGN(4);
    }
    __stack_top = 0x411360;
    .mutable : { *(.data*) *(.bss*) *(COMMON) }
    ASSERT(SIZEOF(.mutable) == 0, "reader requires no static initialization")
    ASSERT(SIZEOF(.reader) <= 4096, "reader exceeds size budget")
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) }
}

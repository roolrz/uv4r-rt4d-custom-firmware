    .rodata 0xb8d9c : { *(.rodata) }
    .data 0x400020 : AT(0x15bbf8) {
        __data_start = .;
        *(.data)
        __data_end = .;
    }
    __data_load = LOADADDR(.data);
    .bss 0x411bf0 (NOLOAD) : {
        __bss_start = .;
        . += 0x26c48;
        __bss_end = .;
    }
    ASSERT(ADDR(.rodata) + SIZEOF(.rodata) == __data_load, "rodata extent")
    ASSERT(__data_end == __bss_start && __bss_end == 0x438838, "RAM extent")

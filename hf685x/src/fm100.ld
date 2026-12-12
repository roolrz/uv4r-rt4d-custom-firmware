OUTPUT_ARCH(arm)
ENTRY(vectors)
SECTIONS {
    .text 0x10000 : { *(.text) }
    ASSERT(SIZEOF(.text) == 0xa8d9c, "unexpected code extent")
    INCLUDE src/memory.ld
}

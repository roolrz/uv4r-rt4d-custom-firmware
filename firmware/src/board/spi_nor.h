#ifndef RADIO_SPI_NOR_H
#define RADIO_SPI_NOR_H

/* JEDEC capacity byte is log2(bytes). Larger parts use dedicated
 * four-byte address opcodes without switching the global address mode. */
#define NOR_ID_CAPACITY        2
#define NOR_MIN_CAPACITY_BITS  20u
#define NOR_MAX_CAPACITY_BITS  26u
#define NOR_ADDRESS_BITS_3B    24u
#define NOR_PAGE_SIZE          256u
#define NOR_SECTOR_SIZE        4096u

#define NOR_READ_ID            0x9fu
#define NOR_READ_STATUS        0x05u
#define NOR_WRITE_ENABLE       0x06u
#define NOR_READ_3B            0x03u
#define NOR_READ_4B            0x13u
#define NOR_PROGRAM_3B         0x02u
#define NOR_PROGRAM_4B         0x12u
#define NOR_ERASE_4K_3B        0x20u
#define NOR_ERASE_4K_4B        0x21u
#define NOR_DUMMY_BYTE         0xffu
#define NOR_STATUS_BUSY        (1u << 0)
#define NOR_STATUS_WEL         (1u << 1)

#endif

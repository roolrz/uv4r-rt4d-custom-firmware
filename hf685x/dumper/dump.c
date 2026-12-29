/* FM100B .32 research reader. The only flash transactions are JEDEC ID and
 * aligned FIFO reads. No receiver, RF stack, status writes or fallback size. */
#include <stdint.h>
#define FLASH_ID_2M 0x0b4015u
#define FLASH_ID_4M 0x0b4016u
#define FLASH_ID_8M 0x0b4017u

#define REG32(addr) (*(volatile uint32_t *)(addr))
#define CLOCK_DISABLE REG32(0x802008)
#define UART_CLOCK (1u << 1)
#define PAD0 REG32(0x802800)
#define PAD1 REG32(0x802804)
#define MUX_LOW REG32(0x802880)
#define PAD_UART 120u
#define UART2_CONFIG REG32(0x802200)
#define UART2_THRESHOLD REG32(0x802204)
#define UART2_STATUS REG32(0x802208)
#define UART2_DATA REG32(0x80220c)
#define UART2_IRQ REG32(0x802210)
#define UART2_FLOW REG32(0x802218)
#define UART2_WAKE REG32(0x80221c)
#define TX_READY (1u << 20)
#define UART_115200_8N1 ( ((26000000u / 115200u - 1u) << 8) | 0x1bu )
#define FIFO_THRESHOLDS 0x1040u
#define FLASH_COMMAND REG32(0x803000)
#define FLASH_RX REG32(0x803008)
#define FLASH_ID REG32(0x803010)
#define BUSY (1u << 31)
#define KEEP (1u << 30)
#define READ_ID 0x74000000u
#define READ_BURST 0x25000000u
#define BURST_BYTES 32u
#define BLOCK_BYTES 1024u
#define BLOCK_MAGIC 0x31444648u /* HFD1 */
#define END_MAGIC 0x31454648u /* HFE1 */
#define ERROR_MAGIC 0x31584648u /* HFX1 */
#define POLL_LIMIT 1000000u

static void uart_init(void)
{
    /* GPIO route 0, stock table at 0x158e30. Polling needs no IRQ unmask. */
    CLOCK_DISABLE &= ~UART_CLOCK;
    PAD0 = PAD_UART;
    PAD1 = PAD_UART;
    MUX_LOW &= ~15u;
    UART2_IRQ = 0;
    UART2_CONFIG = UART_115200_8N1;
    UART2_THRESHOLD = FIFO_THRESHOLDS;
    UART2_FLOW = 0;
    UART2_WAKE = 0;
}

static void send_word(uint32_t value)
{
    for (unsigned i = 0; i < 4; i++) {
        while (!(UART2_STATUS & TX_READY)) {}
        UART2_DATA = value & 255u;
        value >>= 8;
    }
}

static uint32_t emit(uint32_t crc, uint32_t value)
{
    send_word(value);
    crc ^= value;
    for (unsigned i = 0; i < 32; i++)
        crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    return crc;
}

static uint32_t header(uint32_t tag, uint32_t id, uint32_t pass, uint32_t offset)
{
    uint32_t crc = emit(UINT32_MAX, tag);
    crc = emit(crc, id);
    crc = emit(crc, pass);
    return emit(crc, offset);
}

static void fail(uint32_t id, uint32_t offset) __attribute__((noreturn));
static void fail(uint32_t id, uint32_t offset)
{
    send_word(~header(ERROR_MAGIC, id, 0, offset));
    for (;;) {}
}

static void wait_idle(uint32_t id, uint32_t offset)
{
    for (unsigned i = 0; i < POLL_LIMIT; i++)
        if (!(FLASH_COMMAND & BUSY)) return;
    fail(id, offset);
}

static unsigned capacity(uint32_t id)
{
    /* Exact IDs and sizes in .32's profile table. Exclude the default
     * and the 1 MiB part that cannot contain the known update span. */
    switch (id) {
    case 0x1c7015: case FLASH_ID_2M: case 0xc84015: case 0xc22315:
        return 2u << 20;
    case 0x1c7016: case FLASH_ID_4M: case 0x0e4016: case 0xc84016:
    case 0xef4016: case 0x204016:
        return 4u << 20;
    case FLASH_ID_8M:
        return 8u << 20;
    default:
        return 0;
    }
}

void dump(void)
{
    uart_init();
    wait_idle(0, 0);
    FLASH_COMMAND = READ_ID;
    wait_idle(0, 0);
    uint32_t id = FLASH_ID;
    unsigned size = capacity(id);
    if (!size) fail(id, 0);
    for (uint32_t pass = 0; ; pass++) {
        for (unsigned pos = 0; pos < size; pos += BLOCK_BYTES) {
            uint32_t crc = header(BLOCK_MAGIC, id, pass, pos);
            for (unsigned off = pos; off < pos + BLOCK_BYTES; off += BURST_BYTES) {
                uint32_t words[BURST_BYTES / 4];
                wait_idle(id, off);
                FLASH_COMMAND = (FLASH_COMMAND & KEEP) | READ_BURST | off;
                wait_idle(id, off);
                for (unsigned i = 0; i < BURST_BYTES / 4; i++) words[i] = FLASH_RX;
                for (unsigned i = 0; i < BURST_BYTES / 4; i++) crc = emit(crc, words[i]);
            }
            send_word(~crc);
        }
        send_word(~header(END_MAGIC, id, pass, size));
    }
}

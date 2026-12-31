#include "packet_radio.h"
#include "bk4819.h"
#include "board.h"
#include <string.h>

/* One modem on one RF chain. Never run the FIFO and timer concurrently. */
typedef enum { IDLE, LISTEN, BURST, VOICE, WAIT_RELEASE } Phase;
static Phase phase;
static PacketMode mode;
static PacketReport last;
static PacketStats stats;
/* The half-duplex radio only needs one working buffer. Stop TMR7 before
 * returning this storage to the receive decoder. */
static union {
    PacketBits tx;
    AprsDecoder decoder;
    uint8_t mdc[MDC_DATA];
} work;
static unsigned received;
static uint32_t rx_started, frequency, last_poll;
static bool synced;
static const uint8_t saved_regs[] = {
    BK_REG_IRQ_MASK, BK_REG_TONES, BK_REG_TONE1_FREQ, BK_REG_TONE2_FREQ,
    BK_REG_TX_FILTER, BK_REG_FSK_MODE, BK_REG_FSK_CONTROL, BK_REG_SYNC_HIGH,
    BK_REG_SYNC_LOW, BK_REG_FSK_CRC, BK_REG_FSK_LENGTH, BK_REG_FIFO_THRESHOLD
};
static uint16_t saved[sizeof saved_regs];

const PacketReport *packet_last(void) { return &last; }
const PacketStats *packet_stats(void) { return &stats; }

bool packet_hf_frame(const uint8_t *frame, size_t length)
{
    PacketReport report;
    if (length > 253 || !aprs_parse_frame(frame, length, &report)) return false;
    ++stats.decoded;
    ++stats.hf_decoded;
    report.serial = last.serial + 1;
    last = report;
    return true;
}

static void claim(void)
{
    for (unsigned i=0; i<sizeof saved_regs; ++i) saved[i] = board_bk_read(saved_regs[i]);
    board_bk_write(BK_REG_IRQ_MASK,0);
    board_bk_write(BK_REG_IRQ_STATUS,0);
}

static void release(void)
{
    if (phase == BURST && mode != MDC_ID) board_afsk_stop();
    board_bk_write(BK_REG_IRQ_MASK,0);
    board_bk_write(BK_REG_FSK_CONTROL,BK_FSK_CLEAR);
    board_bk_write(BK_REG_TONES,0);
    board_bk_write(BK_REG_IRQ_STATUS,0);
    for (unsigned i=sizeof saved_regs; i; --i) board_bk_write(saved_regs[i-1],saved[i-1]);
    phase = IDLE;
}

static uint16_t interrupts(void)
{
    if (!(board_bk_read(BK_REG_DETECTOR) & BK_IRQ_PENDING)) return 0;
    board_bk_write(BK_REG_IRQ_STATUS,0);
    return board_bk_read(BK_REG_IRQ_STATUS);
}

static void fifo_setup(unsigned bytes, uint32_t sync, bool tx)
{
    /* Hardware verified on DM-UV4R / BK4819: both MDC1200 (1200/1800 Hz) and
     * standard Bell 202 APRS (1200/2200 Hz) decode cleanly via FFSK 1200/1800
     * with flat RX audio (de-emphasis disabled) and Tone2 disabled during RX. */
    board_bk_write(BK_REG_TX_FILTER, tx ? BK_TX_FLAT : BK_RX_FLAT);
    board_bk_write(BK_REG_TONES, tx ? BK_FSK_TONE2 : 0u);
    board_bk_write(BK_REG_TONE2_FREQ, BK_TONE_WORD(1200));
    board_bk_write(BK_REG_FSK_MODE, BK_FSK_TX_1800 | BK_FSK_RX_1800 | BK_FSK_GAIN | BK_FSK_ENABLE);
    board_bk_write(BK_REG_SYNC_HIGH, sync >> 16);
    board_bk_write(BK_REG_SYNC_LOW, sync);
    board_bk_write(BK_REG_FSK_CRC, BK_FSK_CRC_OFF);
    board_bk_write(BK_REG_FSK_LENGTH, (bytes-1)<<8);
}

static void arm(void)
{
    received = 0;
    synced = false;
    board_bk_write(BK_REG_FSK_CONTROL, BK_FSK_CLEAR | BK_FSK_SYNC32);
    board_bk_write(BK_REG_IRQ_STATUS, 0);
    board_bk_write(BK_REG_FSK_CONTROL, BK_FSK_RX | BK_FSK_SYNC32);
}

static void listen(PacketMode next, uint32_t hz10)
{
    claim();
    phase = LISTEN;
    mode = next;
    frequency = hz10;
    if (mode == MDC_ID) fifo_setup(MDC_DATA, 0x724099a7u, false);
    else fifo_setup(256, 0xfefefefeu, false);
    board_bk_write(BK_REG_FIFO_THRESHOLD, (64u<<3) | 1u);
    board_bk_write(BK_REG_IRQ_MASK, BK_IRQ_SYNC | BK_IRQ_FIFO | BK_IRQ_RX_DONE);
    arm();
}

static void receive(const PacketConfig *cfg, uint32_t now)
{
    (void)cfg;
    /* At 1200 bps, one 16-bit FIFO word arrives every 13.3 ms and the hardware
     * RX FIFO holds 8 words (106 ms). Always throttle BK4819 polling to 5 ms
     * so high-priority SPI reads do not preempt LCD refreshes at 8 MHz HICK. */
    if (now - last_poll < 5u) return;
    last_poll = now;
    unsigned irq = interrupts();
    if (irq & BK_IRQ_SYNC) {
        ++stats.syncs;
        synced = true;
        rx_started = now;
        received = 0;
        if (mode != MDC_ID) {
            work.decoder = (AprsDecoder){
                .synced=true, .previous=(board_bk_read(BK_REG_SYNC_STATUS)&BK_SYNC_NEGATIVE)!=0
            };
        }
    }
    if (synced && (irq & (BK_IRQ_FIFO | BK_IRQ_RX_DONE))) {
        ++stats.words;
        uint16_t word = board_bk_read(BK_REG_FIFO);
        for (unsigned j=0; j<2; ++j) {
            uint8_t byte = word >> (8*j);
            if (mode == MDC_ID) {
                work.mdc[received++] = byte;
                if (received == MDC_DATA) {
                    uint16_t id;
                    if (mdc_decode(work.mdc,&id)) {
                        ++stats.decoded;
                        last = (PacketReport){.serial=last.serial+1,.kind=MDC_ID,.id=id};
                    }
                    arm();
                    return;
                }
            } else {
                PacketReport report;
                for (unsigned mask=128; mask; mask>>=1) {
                    if (aprs_receive(&work.decoder,(byte & mask)!=0,&report)) {
                        ++stats.decoded;
                        report.serial=last.serial+1;
                        last = report;
                        arm();
                        return;
                    }
                }
            }
        }
    }
    if ((irq & BK_IRQ_RX_DONE) || (synced && now-rx_started > (mode==MDC_ID ? 180u : 1800u)))
        arm();
}

static void transmit(PacketMode next)
{
    claim();
    phase = BURST;
    mode = next;
    board_bk_write(BK_REG_TX_FILTER,BK_TX_FLAT);
    if (mode != MDC_ID) {
        board_bk_write(BK_REG_TONE1_FREQ,BK_TONE_WORD(2200));
        board_bk_write(BK_REG_TONES,BK_AFSK_TONE1);
        board_afsk_start(work.tx.bytes,work.tx.bits);
        return;
    }
    fifo_setup(MDC_BYTES, 0, true);
    unsigned control = BK_FSK_SYNC32 | (15u << 4);
    board_bk_write(BK_REG_FSK_CONTROL,control | BK_FSK_CLEAR);
    board_bk_write(BK_REG_FSK_CONTROL,control);
    for (unsigned i=0; i<MDC_BYTES; i+=2)
        board_bk_write(BK_REG_FIFO,work.tx.bytes[i] | work.tx.bytes[i+1]<<8);
    board_bk_write(BK_REG_IRQ_MASK,BK_IRQ_TX_DONE);
    board_bk_write(BK_REG_FSK_CONTROL,control | BK_FSK_TX);
}

void packet_radio_update(FmReceiver *rx, const FmCalibration *cal, const FmSettings *s,
                         bool enabled, bool monitor, bool ptt, bool allowed,
                         const PacketConfig *cfg, uint32_t now)
{
    PacketMode next = enabled && !s->scan ? cfg->mode : PACKET_OFF;
    if (phase==WAIT_RELEASE && !board_ptt_pressed()) phase=IDLE;
    if (phase==LISTEN && (next!=mode || frequency!=s->frequency_10hz || ptt || !rx->status.valid))
        release();
    if (phase==BURST || phase==VOICE) {
        unsigned age = now-rx->tx_started;
        bool keep = next==mode && ptt && allowed && !s->scan &&
                    rx->settings.frequency_10hz==s->frequency_10hz &&
                    rx->settings.tx_10hz==s->tx_10hz && s->power==rx->settings.power &&
                    (!s->tx_limit_ms || age<s->tx_limit_ms);
        if (phase==BURST) {
            bool done = mode==MDC_ID ? (interrupts() & BK_IRQ_TX_DONE)!=0 : board_afsk_done();
            if (keep && !done && age < (mode==MDC_ID ? 500u : 1600u)) return;
            release();
            if (keep && done && mode==MDC_ID && board_ptt_pressed()) {
                board_bk_write(BK_REG_ENABLE,BK_ENABLE_TX);
                phase=VOICE;
            } else keep=false;
        }
        if (!keep) phase=WAIT_RELEASE;
    }
    bool key = ptt && phase!=WAIT_RELEASE;
    rx->packet_tx = next!=PACKET_OFF;
    bool was_tx = rx->status.transmitting;
    if (key && !was_tx && !rx->ptt_latched && next!=PACKET_OFF) {
        if (next==MDC_ID && cfg->id) mdc_encode(work.tx.bytes,cfg->id);
        else if (!aprs_encode(cfg,&work.tx)) allowed=false;
    }
    fm_rx_update(rx,cal,s,enabled,monitor,key,allowed);
    if (rx->status.transmitting) {
        if (!was_tx && next!=PACKET_OFF) transmit(next);
        return;
    }
    if (phase==VOICE) phase=IDLE;
    if (phase==IDLE && next!=PACKET_OFF && rx->status.valid && !ptt)
        listen(next,s->frequency_10hz);
    if (phase==LISTEN) receive(cfg,now);
}

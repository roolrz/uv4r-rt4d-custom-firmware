#ifndef RADIO_HF6853_H
#define RADIO_HF6853_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hf6853_protocol.h"

typedef struct {
    void (*power)(bool enabled);
    bool (*write)(const uint8_t *bytes, size_t size);
} Hf6853Io;

typedef enum {
    HF6853_WAIT_READY,
    HF6853_POWER_OFF,
    HF6853_WAIT_REPLY,
    HF6853_LISTEN
} Hf6853Phase;

typedef struct {
    uint32_t valid_frames;
    uint32_t invalid_frames;
    uint32_t timeouts;
    uint32_t write_errors;
    uint32_t version_replies;
    uint8_t version[4];
    bool version_received;
    bool startup_sent;
} Hf6853Stats;

/* Check all four bytes. Unknown future builds must advertise capabilities
 * explicitly before we send any mode-specific command. */
static inline bool hf6853_multimode(const Hf6853Stats *stats)
{
    const uint8_t *v = stats->version;
    return stats->version_received && v[0] == 2 && v[1] == 1 && v[2] == 0 && v[3] == 0;
}

typedef struct {
    uint32_t source;
    uint32_t destination;
    uint32_t sequence;
    uint8_t state;
    uint8_t type;
} Hf6853Call;

/* Several notifications can arrive in one UART drain. RX is a level,
 * while TX completion and failures must survive later notifications. */
typedef struct {
    bool tx_started;
    bool tx_finished;
    bool abort_tx;
    bool repeater_failed;
    bool uart_loss;
    bool woke;
} Hf6853Events;

typedef struct {
    Hf6853Io io;
    void (*on_frame)(const uint8_t *frame, size_t size);
    Hf6853Events events;
    Hf6853Stats stats;
    Hf6853Phase phase;
    uint32_t phase_start_ms;
    uint32_t last_rx_ms;
    uint32_t busy_since_ms;
    size_t rx_count;
    size_t boot_step;
    bool ysf_capable;
    bool ysf_tx_capable;
    bool ysf_radio_id;
    bool ysf_channel_tx;
    uint8_t stream_config;
    uint16_t stream_generation;
    char stream_source[HF_YSF_CALL_SIZE + 1];
    uint8_t ysf_dg;
    uint32_t stream_rx_ms;
    bool ready;
    bool reply_received;
    bool boot_write_failed;
    bool channel_busy;
    bool receiving_call;
    bool quality_valid;
    bool asleep;
    uint8_t quality;
    uint8_t rx_slot;
    Hf6853Call call;
    uint8_t expected_reply;
    uint8_t reply_status;
    bool pending;
    uint8_t rx[HF6853_FRAME_OVERHEAD + HF6853_MAX_PAYLOAD];
} Hf6853;

size_t hf6853_make_frame(uint8_t *out, size_t capacity, uint8_t command, uint8_t direction,
                         uint8_t status, const uint8_t *payload, size_t length);
void hf6853_start(Hf6853 *modem, Hf6853Io io, uint32_t now_ms);
void hf6853_receive(Hf6853 *modem, uint8_t byte, uint32_t now_ms);
void hf6853_discard_rx(Hf6853 *modem);
void hf6853_tick(Hf6853 *modem, uint32_t now_ms);
typedef enum { HF_COMPUTE_SUM, HF_ZERO_SUM } HfChecksumMode;

bool hf6853_command(Hf6853 *modem, uint8_t command, uint8_t status, const uint8_t *payload,
                    size_t length, HfChecksumMode checksum_mode);
void hf6853_query_quality(Hf6853 *modem);
void hf6853_query_version(Hf6853 *modem);
void hf6853_recover(Hf6853 *modem, uint32_t now_ms);

#endif

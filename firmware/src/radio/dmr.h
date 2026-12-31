#ifndef RADIO_DMR_H
#define RADIO_DMR_H

#include "codeplug.h"
#include "hf6853.h"

enum {
    DMR_GROUP_SIZE = 32, DMR_SETTINGS_SIZE = 0x204, DMR_ID_TEXT_SIZE = 9,
    DMR_CONTACT_COUNT = 10000, DMR_LOG_COUNT = 999
};

typedef bool (*DmrFlashRead)(uint32_t address, uint8_t *out, size_t size);

typedef struct {
    uint32_t id;
    uint8_t type;
    char name[17];
} DmrContact;

typedef struct {
    uint32_t id;
    uint8_t type;
    bool incoming;
} DmrLogPeer;

typedef struct {
    StockChannel channel;
    /* Packed decimal IDs, as stored by the stock codeplug and sent to HF6853. */
    uint32_t radio_id;
    uint32_t contact_id;
    uint32_t groups[DMR_GROUP_SIZE];
    uint8_t group_count;
    uint8_t contact_type;
    uint8_t tx_level;
    uint8_t rx_level;
    uint8_t setting_4d;
    uint8_t setting_55;
    uint8_t setting_5d;
    uint8_t setting_0c;
    uint8_t mic[2];
    bool tx_permitted;
    bool ultra_low;
} DmrProfile;

typedef enum {
    DMR_IDLE, DMR_STARTING, DMR_CONFIGURING, DMR_LISTENING, DMR_TX_BIAS, DMR_KEYING, DMR_TX, DMR_UNKEYING,
    DMR_RETUNING, DMR_LEAVING, DMR_ERROR
} DmrPhase;

typedef enum { DMR_OFF, DMR_SELECTED, DMR_RESELECT } DmrSelection;

typedef struct {
    DmrPhase phase;
    Hf6853Call call;
    uint8_t quality;
    uint8_t rx_slot;
    bool quality_valid;
    bool busy;
    bool ptt_blocked;
    bool repeater_failed;
    bool stream_unavailable;
    bool stream_rx_only;
    char stream_source[YSF_CALL_LENGTH + 1];
} DmrStatus;

typedef struct {
    DmrStatus status;
    size_t step;
    uint32_t started;
    uint32_t tx_started;
    uint32_t last_quality_query;
    bool ptt_latched;
    bool stream_key_after_bias;
    bool config_retried;
    bool fm_released;
    bool wake_seen;
    bool wake_retried;
} DmrRadio;

typedef enum { DMR_PROFILE_READY, DMR_PROFILE_UNSUPPORTED, DMR_PROFILE_READ_ERROR } DmrProfileResult;

DmrProfileResult dmr_load(DmrProfile *profile, const StockChannel *channel, const uint8_t *settings,
                          uint8_t submode, DmrFlashRead read);
bool dmr_set_target(DmrProfile *profile, uint32_t decimal, bool group);
bool dmr_read_contact(DmrFlashRead read, unsigned index, DmrContact *contact);
bool dmr_read_log_peer(DmrFlashRead read, unsigned index, DmrLogPeer *peer);
void dmr_id_text(char out[DMR_ID_TEXT_SIZE], uint32_t packed);
bool dmr_prepare_fm(DmrRadio *dmr, Hf6853 *modem, uint32_t now);
/* Both digital modes apply ultra-low PA bias only after channel setup.
 * A PTT request requires its own empty 0xB8 acknowledgement. */
typedef enum { BIAS_WAITING, BIAS_READY, BIAS_DENIED, BIAS_FAILED } BiasResult;
bool digital_set_bias(Hf6853 *modem, uint32_t tx_10hz);
bool digital_begin_bias(DmrRadio *radio, Hf6853 *hf, const DmrProfile *profile, uint32_t now);
BiasResult digital_poll_bias(DmrRadio *radio, Hf6853 *hf, const DmrProfile *profile,
                             uint32_t now, bool woke);
void stream_tick(DmrRadio *radio, Hf6853 *modem, const DmrProfile *profile, uint32_t now,
              DmrSelection selection, bool ptt, bool tx_allowed);
void dmr_tick(DmrRadio *dmr, Hf6853 *modem, const DmrProfile *profile, uint32_t now,
              DmrSelection selection, bool ptt, bool tx_allowed);

#endif

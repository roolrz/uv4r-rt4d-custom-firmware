#include "aprs_hf.h"

enum Phase { OFF, BOOT, CONFIGURE, SET_BIAS, WAIT_BIAS, LISTEN, KEYING, SENDING, CANCEL, ERROR };
enum { BOOT_MS=9000, CONFIG_MS=600, BIAS_MS=150, KEY_MS=400, SEND_MS=1800, CANCEL_MS=300 };

static struct {
    enum Phase phase;
    uint16_t token;
    uint32_t since, received, ready;
    FmSettings channel;
    bool tx, held, blocked, carrier;
} link;

bool aprs_hf_native(const Hf6853 *hf)
{
    const uint8_t *v=hf->stats.version;
    /* Remember the hardware across power cycles. Require a fresh capability
     * before configuration, even when the previous boot supported TX. */
    return hf6853_multimode(&hf->stats) ||
           (hf->stats.version_received && v[0]==2 && v[1]==0 && v[2]==1 && v[3]==16);
}

void aprs_hf_stats(PacketStats *stats)
{
    stats->hf_ready += link.ready;
    stats->hf_listening |= link.phase==LISTEN;
}

static void enter(enum Phase next, uint32_t now)
{
    link.phase=next;
    link.since=now;
}

static void fail(Hf6853 *hf, uint32_t now)
{
    hf6853_recover(hf,now);
    enter(ERROR,now);
}

void aprs_hf_stop(Hf6853 *hf, uint32_t now)
{
    if (link.phase!=OFF && link.phase!=ERROR) hf6853_recover(hf,now);
    link.phase=OFF;
}

void aprs_hf_reply(const uint8_t *frame, size_t size, uint32_t now)
{
    if (link.phase==OFF || size<HF6853_FRAME_OVERHEAD+2 ||
        frame[HF_DIRECTION]!=HF_DIRECTION_MODULE) return;
    const uint8_t *p=frame+HF6853_HEADER_SIZE;
    if (((unsigned)p[0]<<8 | p[1])!=link.token) return;
    unsigned op=frame[HF_COMMAND], status=frame[HF_STATUS];
    size_t n=size-HF6853_FRAME_OVERHEAD-2;
    if (n) {
        if (op==HF_CMD_APRS_FRAME && status==HF_CALL_RX_START && link.phase==LISTEN &&
            packet_hf_frame(p+2,n)) {
            link.carrier=true;
            link.received=now;
        }
        return;
    }
    if (op==HF_CMD_APRS_RX && link.phase==CONFIGURE) {
        if (status!=HF_STATUS_OK) enter(ERROR,now);
        else {
            ++link.ready;
            enter(link.tx && link.channel.power==FM_POWER_ULTRA_LOW ? SET_BIAS : LISTEN,now);
        }
    } else if (op==HF_CMD_APRS_SEND && link.phase==KEYING) {
        link.blocked=status!=HF_STATUS_OK;
        enter(link.blocked ? LISTEN : SENDING,now);
    } else if (op==HF_CMD_APRS_CANCEL && link.phase==CANCEL && status==HF_STATUS_OK) {
        enter(LISTEN,now);
    } else if (op==HF_CMD_APRS_FRAME && (status==HF_APRS_SENT || status==HF_APRS_ABORTED) &&
               (link.phase==KEYING || link.phase==SENDING || link.phase==CANCEL)) {
        link.blocked=status==HF_APRS_ABORTED;
        enter(LISTEN,now);
    }
}

static bool command(Hf6853 *hf, unsigned op, uint8_t *data, size_t n)
{
    data[0]=link.token>>8;
    data[1]=link.token;
    return hf6853_command(hf,op,HF_REQUEST,data,n,HF_COMPUTE_SUM);
}

static bool tune(Hf6853 *hf)
{
    uint32_t rx=link.channel.frequency_10hz, tx=link.tx ? link.channel.tx_10hz : rx;
    unsigned seconds=link.channel.tx_limit_ms/1000u;
    uint8_t data[]={0,0,rx>>24,rx>>16,rx>>8,rx,tx>>24,tx>>16,tx>>8,tx,
                    link.tx,link.channel.power==FM_POWER_HIGH,seconds>>8,seconds,link.channel.tx_admit};
    ++link.token;
    return command(hf,HF_CMD_APRS_RX,data,sizeof data);
}

FmStatus aprs_hf_tick(Hf6853 *hf, DmrRadio *radio, const FmSettings *fm,
                      const PacketConfig *cfg, bool permitted, bool ptt, bool pressed, uint32_t now)
{
    _Static_assert(APRS_UI_MAX+2 <= HF6853_MAX_COMMAND_PAYLOAD,"APRS command size");
    static uint8_t data[2+APRS_UI_MAX];
    uint32_t rx=fm->frequency_10hz, tx=fm->tx_10hz ? fm->tx_10hz : rx;
    FmBand a,b;
    bool allow=!fm->receive_only && cfg->mode!=APRS_LISTEN && fm_band(rx,&a) &&
               fm_band(tx,&b) && a==b && fm->power<FM_POWER_COUNT;
    FmStatus out={.frequency_10hz=rx,.hf_aprs=true};
    if (radio->status.phase!=DMR_IDLE) return out;
    if (link.phase==OFF || rx!=link.channel.frequency_10hz || tx!=link.channel.tx_10hz ||
        fm->power!=link.channel.power || allow!=link.tx || fm->tx_admit!=link.channel.tx_admit ||
        fm->tx_limit_ms!=link.channel.tx_limit_ms) {
        if (link.phase!=OFF || radio->fm_released) hf6853_recover(hf,now);
        radio->fm_released=false;
        link.channel=*fm;
        link.channel.tx_10hz=tx;
        link.tx=allow;
        link.held=pressed;
        link.carrier=link.blocked=false;
        enter(BOOT,now);
    }
    if (!pressed) link.held=link.blocked=false;
    bool start=ptt && !link.held;
    if (ptt) link.held=true;
    if (start && link.phase!=LISTEN) link.blocked=true;
    if (link.phase!=BOOT && link.phase!=ERROR &&
        (hf->phase!=HF6853_LISTEN || hf->events.uart_loss)) fail(hf,now);
    uint32_t age=now-link.since;
    switch (link.phase) {
    case BOOT:
        if (age>=BOOT_MS) fail(hf,now);
        else if (hf->phase==HF6853_LISTEN && hf->stats.startup_sent) {
            if (hf->ysf_channel_tx && tune(hf)) enter(CONFIGURE,now);
            else fail(hf,now);
        }
        break;
    case CONFIGURE:
        if (age>=CONFIG_MS) fail(hf,now);
        break;
    case SET_BIAS:
        if (digital_set_bias(hf,tx)) enter(WAIT_BIAS,now);
        else fail(hf,now);
        break;
    case WAIT_BIAS:
        if (hf->expected_reply!=HF6853_RUNTIME_PA_BIAS || age>=BIAS_MS) fail(hf,now);
        else if (!hf->pending) enter(hf->reply_status==HF_STATUS_OK ? LISTEN : ERROR,now);
        break;
    case LISTEN:
        if (start) {
            size_t n=allow && permitted ? aprs_ui(cfg,data+2) : 0;
            link.carrier=false;
            link.blocked=!n;
            if (n) {
                if (command(hf,HF_CMD_APRS_SEND,data,n+2)) enter(KEYING,now);
                else fail(hf,now);
            }
        }
        break;
    case KEYING:
    case SENDING:
        if (!ptt || !permitted || age>=(link.phase==KEYING ? KEY_MS : SEND_MS)) {
            if (command(hf,HF_CMD_APRS_CANCEL,data,2)) enter(CANCEL,now);
            else fail(hf,now);
        }
        break;
    case CANCEL:
        if (age>=CANCEL_MS) fail(hf,now);
        break;
    default: break;
    }
    if (now-link.received>=250) link.carrier=false;
    out.active=link.phase>=LISTEN;
    out.valid=out.active && link.phase!=ERROR;
    out.transmitting=link.phase==SENDING;
    out.rf_carrier=out.carrier=link.phase==LISTEN && link.carrier;
    out.tx_blocked=pressed && link.blocked;
    out.tuned_at=link.since;
    return out;
}

#ifndef RADIO_HF6853_PROTOCOL_H
#define RADIO_HF6853_PROTOCOL_H

/* DM-UV4R V3.16 UART format. Multi-byte header fields are big endian. */
#define HF6853_SOF                 0x68u
#define HF6853_EOF                 0x10u
#define HF6853_HEADER_SIZE         8u
#define HF6853_FRAME_OVERHEAD      (HF6853_HEADER_SIZE + 1u)
#define HF6853_MAX_PAYLOAD         511u
#define HF6853_MAX_COMMAND_PAYLOAD 129u /* count + 32 four-byte group IDs */

enum {
    HF_START, HF_COMMAND, HF_DIRECTION, HF_STATUS,
    HF_SUM_HIGH, HF_SUM_LOW, HF_LENGTH_HIGH, HF_LENGTH_LOW
};

#define HF_DIRECTION_HOST          1u
#define HF_DIRECTION_MODULE        0u
#define HF_DIR_SLEEP               0x3eu
#define HF_DIR_WAKE                0x3fu
#define HF_REQUEST                 0x01u
#define HF_PTT_RELEASE             0xffu
#define HF_STATUS_OK               0x00u
#define HF_STATUS_UNSET            0xffu

#define HF_CMD_APRS_RX                     0xd0u
#define HF_CMD_APRS_SEND                   0xd1u
#define HF_CMD_APRS_CANCEL                 0xd2u
#define HF_APRS_SENT                       0x61u
#define HF_APRS_ABORTED                    0x62u
#define HF_CMD_APRS_FRAME                  0xd4u

/* Command byte. Numeric suffixes identify opaque vendor settings. */
#define HF_CMD_TX_LEVEL                    0x02u
#define HF_CMD_RX_STATE                    0x04u
#define HF_CMD_QUALITY                     0x05u
#define HF_CMD_CALL                        0x06u
#define HF_CMD_RX_LEVEL                    0x0bu
#define HF_CMD_SETTING_0C                  0x0cu
#define HF_CMD_READY                       0x1au
#define HF_CMD_VERSION                     0x25u
#define HF_CMD_RADIO_ID                    0x2au
#define HF_CMD_STOP_RX                     0x3eu
#define HF_CMD_LEAVE_DMR                   0x42u
#define HF_CMD_BOOT_45                     0x45u
#define HF_CMD_BOOT_48                     0x48u
#define HF_CMD_MIC                         0x49u
#define HF_CMD_BOOT_4C                     0x4cu
#define HF_CMD_SETTING_4D                  0x4du
#define HF_CMD_SETTING_55                  0x55u
#define HF_CMD_BOOT_57                     0x57u
#define HF_CMD_CHANNEL_ACTIVITY            0x59u
#define HF_CMD_SETTING_5D                  0x5du
#define HF_CMD_SLOT                        0x62u
#define HF_CMD_CONFIG_81                   0x81u
#define HF_CMD_CHANNEL                     0x82u
#define HF_CMD_RX_GROUP                    0x84u
#define HF6853_RUNTIME_PA_BIAS             0xb8u

/* Independent HF layouts. For these four modes the commands following
 * CONFIG are KEY, RELEASE, KEEPALIVE and RX report, in that order. */
enum {
    HF_CMD_M17_CONFIG = 0xd8, HF_CMD_NXDN_CONFIG = 0xe6,
    HF_CMD_P25_CONFIG = 0xf0, HF_CMD_DSTAR_CONFIG = 0xf5,
    HF_DV_KEY = 1, HF_DV_RELEASE, HF_DV_KEEPALIVE, HF_DV_REPORT
};

/* Version suffix YSF1 supports RX only. YSF2 also supports KEY and RELEASE.
 * YSF3 accepts a five-character radio ID after the space-padded callsign.
 * YSF4 appends TX frequency and supervises active PTT with keepalives.
 * Requests and replies begin with a big-endian channel generation. */
#define HF_CMD_YSF_CONFIG                  0xe0u
#define HF_YSF_KEY_DENIED                  0x01u
#define HF_CMD_YSF_KEY                     0xe1u
#define HF_CMD_YSF_RELEASE                 0xe2u
#define HF_CMD_YSF_RX                      0xe3u
#define HF_CMD_YSF_KEEPALIVE               0xe5u
#define HF_YSF_CALL_SIZE                   10u
#define HF_YSF_RADIO_ID_SIZE               5u
#define HF_YSF_TOKEN_SIZE                  2u
enum {
    HF_YSF_FREQUENCY = HF_YSF_TOKEN_SIZE, /* 10 Hz units, little endian */
    HF_YSF_RX_DG = HF_YSF_FREQUENCY + 4, HF_YSF_TX_DG,
    HF_YSF_TX_ALLOWED, HF_YSF_POWER, HF_YSF_TIMEOUT_LO, HF_YSF_TIMEOUT_HI,
    HF_YSF_CALLSIGN, HF_YSF_CONFIG_SIZE = HF_YSF_CALLSIGN + HF_YSF_CALL_SIZE,
    HF_YSF_RADIO_ID = HF_YSF_CONFIG_SIZE,
    HF_YSF_CONFIG_WITH_ID = HF_YSF_RADIO_ID + HF_YSF_RADIO_ID_SIZE,
    HF_YSF_TX_FREQUENCY = HF_YSF_CONFIG_WITH_ID,
    HF_YSF_CHANNEL_CONFIG = HF_YSF_TX_FREQUENCY + 4
};

/* Status byte of HF_CMD_CALL, independent of the command byte. */
#define HF_CALL_RX_START                   0x60u
#define HF_CALL_TX_START                   0x61u
#define HF_CALL_TX_END                     0x62u
#define HF_CALL_REPEATER_FAILED            0x6cu
#define HF_CALL_RESET                      0x6du
#define HF_CALL_TX_END_ALT                 0x6eu
#define HF_CALL_RX_END                     0x6fu
/* Stock 0x0801E07E / FM100B 0x132e: repeater CSBK activation in progress. */
#define HF_CALL_REPEATER_WAKING            0x75u

/* Channel request. Reserved bytes are sent as zero. */
#define HF_CHANNEL_SIZE            20u
#define HF_CHANNEL_SLOT            0u
#define HF_CHANNEL_COLOR_CODE      1u
#define HF_CHANNEL_OPTION          2u
#define HF_CHANNEL_RX_HZ           3u
#define HF_CHANNEL_TX_HZ           7u
#define HF_CHANNEL_CALL_TYPE       11u
#define HF_CHANNEL_TARGET_ID       12u
#define HF_CHANNEL_POWER           17u

/* CALL requests and RX_START share the type and destination prefix. */
#define HF_CALL_TYPE               0u
#define HF_CALL_DESTINATION        1u
#define HF_CALL_SOURCE             5u
#define HF_CALL_REQUEST_SIZE       5u
#define HF_CALL_RX_MIN_SIZE        9u
#define HF_SLOT_REPORT_SIZE        10u
#define HF_SLOT_MASK               0x03u
#define HF_RX_STATE_ENDED          3u
#define HF_QUALITY_SELECTOR        2u

/* Stock stop request repeats a single byte and omits the checksum. */
#define HF_STOP_RX_SIZE            15u
#define HF_STOP_RX_FILL            0x0fu

#define HF_BIAS_SET                1u
#define HF_BIAS_UHF                1u
#define HF_BIAS_VHF                2u
#define HF_BIAS_FIRST_GROUP        1u
#define HF_BIAS_FIRST_TABLE        1u

#endif

#ifndef RADIO_BK4819_H
#define RADIO_BK4819_H

/* BK4819 v3 register list (2020-12-18). STOCK_* marks undocumented
 * addresses used by the DM-UV4R. Only the read transaction sets bit 7. */
#define BK_READ_FLAG                0x80u
#define BK_REG_RESET                0x00u
#define BK_REG_REVISION             0x01u
#define BK_REG_SUBAUDIO_FREQ        0x07u
#define BK_REG_DCS_CODE             0x08u
#define BK_REG_DETECTOR             0x0cu
#define BK_REG_AGC_GAIN_0           0x10u
#define BK_REG_AGC_GAIN_1           0x11u
#define BK_REG_AGC_GAIN_2           0x12u
#define BK_REG_AGC_GAIN_3           0x13u
#define BK_REG_AGC_GAIN_4           0x14u
#define BK_REG_STOCK_1E             0x1eu
#define BK_REG_PLL                  0x1fu
#define BK_REG_STOCK_26             0x26u
#define BK_REG_EXPANDER             0x28u
#define BK_REG_COMPRESSOR           0x29u
#define BK_REG_ENABLE               0x30u
#define BK_REG_FEATURES             0x31u
#define BK_REG_GPIO                 0x33u
#define BK_REG_GPIO_MUX_4_6         0x34u
#define BK_REG_GPIO_MUX_0_3         0x35u
#define BK_REG_PA                   0x36u
#define BK_REG_POWER                0x37u
#define BK_REG_FREQ_LOW             0x38u
#define BK_REG_FREQ_HIGH            0x39u
#define BK_REG_BAND_THRESHOLD       0x3eu
#define BK_REG_DEVIATION            0x40u
#define BK_REG_BANDWIDTH            0x43u
#define BK_REG_AF_HIGH_A            0x44u
#define BK_REG_AF_HIGH_B            0x45u
#define BK_REG_AF_OUTPUT            0x47u
#define BK_REG_AF_GAIN              0x48u
#define BK_REG_AGC_THRESHOLD        0x49u
#define BK_REG_GLITCH_0             0x4du
#define BK_REG_GLITCH_1             0x4eu
#define BK_REG_NOISE_THRESHOLD      0x4fu
#define BK_REG_SUBAUDIO             0x51u
#define BK_REG_CTCSS_DETECT         0x52u
#define BK_REG_AF_LOW_A             0x54u
#define BK_REG_AF_LOW_B             0x55u
#define BK_REG_RSSI                 0x67u
#define BK_REG_TONE1_FREQ           0x71u
#define BK_REG_AFC                  0x73u
#define BK_REG_AF_HIGH_SINGLE       0x74u
#define BK_REG_AF_LOW_SINGLE        0x75u
#define BK_REG_RSSI_THRESHOLD       0x78u
#define BK_REG_STOCK_7B             0x7bu
#define BK_REG_MIC_GAIN             0x7du

/* FSK FIFO and tone generator. FIFO words contain the earlier byte in bits 7:0. */
#define BK_REG_IRQ_STATUS           0x02u
#define BK_REG_SYNC_STATUS          0x0bu
#define BK_SYNC_NEGATIVE            (1u << 7)
#define BK_REG_IRQ_MASK             0x3fu
#define BK_REG_TX_FILTER            0x2bu
#define BK_REG_FSK_MODE             0x58u
#define BK_REG_FSK_CONTROL          0x59u
#define BK_REG_SYNC_HIGH            0x5au
#define BK_REG_SYNC_LOW             0x5bu
#define BK_REG_FSK_CRC              0x5cu
#define BK_REG_FSK_LENGTH           0x5du
#define BK_REG_FIFO_THRESHOLD       0x5eu
#define BK_REG_FIFO                 0x5fu
#define BK_REG_TONES                0x70u
#define BK_REG_TONE2_FREQ           0x72u
#define BK_IRQ_PENDING              (1u << 0)
#define BK_IRQ_SYNC                 (1u << 1)
#define BK_IRQ_FIFO                 (1u << 12)
#define BK_IRQ_RX_DONE              (1u << 13)
#define BK_IRQ_TX_DONE              (1u << 15)
#define BK_MIC_ADC                  (1u << 2)
#define BK_FSK_CLEAR                (3u << 14)
#define BK_FSK_RX                   (1u << 12)
#define BK_FSK_TX                   (1u << 11)
#define BK_FSK_SYNC32               (1u << 3)
#define BK_FSK_TX_1800              (1u << 13)
#define BK_FSK_RX_1800              ((7u << 10) | (1u << 1))
#define BK_FSK_RX_2400              ((4u << 10) | (4u << 1))
#define BK_FSK_GAIN                 (3u << 8)
#define BK_FSK_ENABLE               1u
#define BK_FSK_CRC_OFF              0x5625u
#define BK_FSK_TONE2                ((1u << 7) | 96u)
#define BK_AFSK_TONE1               ((1u << 15) | (64u << 8))
#define BK_TONE_WORD(hz)            (((hz) * 338311u + 16384u) >> 15)
#define BK_TX_FLAT                  ((1u << 2) | 1u)
#define BK_RX_FLAT                  (7u << 8)

/* Detector status and RSSI readback. */
#define BK_CARRIER                  (1u << 1)
#define BK_CTCSS_FOUND              (1u << 10)
#define BK_TONE_INVALID             (1u << 11)
#define BK_CTCSS_TYPE_MASK          (3u << 12)
#define BK_DCS_NORMAL               (1u << 14)
#define BK_DCS_REVERSE              (1u << 15)
#define BK_DCS_TYPE_MASK            (BK_DCS_NORMAL | BK_DCS_REVERSE)
#define BK_RSSI_MASK                0x01ffu

/* Control fields. */
#define BK_RESET_ASSERT             (1u << 15)
#define BK_SCRAMBLE_ENABLE          (1u << 1)
#define BK_COMPANDER_ENABLE         (1u << 3)
#define BK_AFC_DISABLE              (1u << 4)
#define BK_PA_ENABLE                (1u << 7)
#define BK_PA_BIAS_SHIFT            10
#define BK_AF_GAIN_SHIFT            4
#define BK_DCS_HIGH_WORD            (1u << 15)
#define BK_DCS_HALF_MASK            0x0fffu
#define BK_DCS_HALF_BITS            12

/* DM-UV4R GPIO routing on the BK4819. */
#define BK_ROUTE_MASK               0x003eu
#define BK_TX_ROUTE_MASK            0x002cu
#define BK_ROUTE_VHF_RX             0x0002u
#define BK_ROUTE_UHF_RX             0x0010u
#define BK_ROUTE_VHF_TX             0x000cu
#define BK_ROUTE_UHF_TX             0x0028u

/* Complete register words from V3.16, including reserved bits. */
#define BK_POWER_RX                 0x1f0fu
#define BK_POWER_DEFAULT            0x1d0fu
#define BK_ENABLE_IDLE              0x0200u
#define BK_ENABLE_RX                0xbff1u
#define BK_ENABLE_TX                0xc1feu
#define BK_SUBAUDIO_CTCSS           0x9041u
#define BK_SUBAUDIO_DCS             0x802au
#define BK_SUBAUDIO_DCS_REVERSE     0xa02au
#define BK_DCS_RATE                 0x0ad7u
#define BK_TONE1_DEFAULT            0x68dcu
#define BK_AF_MUTE                  0x6040u
#define BK_AF_FM                    0x6140u
#define BK_BW_NARROW                0x4048u
#define BK_BW_WIDE                  0x3028u
#define BK_EXPANDER_DEFAULT         0x6b38u
#define BK_COMPRESSOR_DEFAULT       0xab40u
#define BK_GLITCH_0_BASE            0xa000u
#define BK_GLITCH_1_BASE            0x6f00u
#define BK_AF_GAIN_BASE             0xb00fu
#define BK_MIC_GAIN_BASE            0xe940u
#define BK_CTCSS_THRESHOLDS         0x028fu
#define BK_PA_DRIVE_STOCK           0x007fu
#define BK_PA_DRIVE_MIN             0x0040u

#endif

#ifndef FM100_SERVICE_PC_H
#define FM100_SERVICE_PC_H

/* FM100B ARM entry points used as Service callback IDs in the offline model.
 * Keep aliases distinct so traces preserve the original call target. */

/* Diagnostic callbacks */
#define PC_SERIAL_DEBUG               0x40678
#define PC_FRAME_LOG                  0xa03e8

/* Kernel */
#define PC_MUTEX_NEW                  0x9ed4c
#define PC_MUTEX_TAKE                 0x9edb8
#define PC_MUTEX_GIVE                 0x9ef18
#define PC_EVENT_SEND                 0x9f050
#define PC_MQ_SEND                    0x9f73c
#define PC_TIMER_DETACH               0xa1a18
#define PC_TIMER_NEW                  0xa1a48
#define PC_TIMER_DELETE               0xa1a9c
#define PC_TIMER_START                0xa1acc
#define PC_TIMER_STOP                 0xa1be8
#define PC_TIMER_CONTROL              0xa1c48

/* Worker queues and timers */
#define PC_QUEUE_POST                 0x7eb60
#define PC_TIMER_ARM_HANDLE           0x7fbb8
#define PC_TIMER_DETACH_HANDLE        0x7fbe4
#define PC_TIMER_CALLBACK             0x7f0cc
#define PC_TIMER_START_SLOT           0x7f558
#define PC_TIMER_SCHEDULE             0x7f7b4
#define PC_TIMER_CANCEL               0x7f938
#define PC_TIMER_SLOT_PERIOD            0x7f3ec
#define PC_SP_TIMER_START             0x58368
#define PC_SP_TIMER_STOP              0x58698

/* Radio */
#define PC_RF_UPDATE_FLAGS            0x48544
#define PC_RF_MARK_STARTED            0x48564
#define PC_RF_SET_OPTION              0x83574
#define PC_RF_NOOP                    0x4970c
#define PC_RF_SET_CORRECTION          0x49710
#define PC_RF_SET_TRIM                0x49728
#define PC_RF_SET_TX_FREQ             0x49510
#define PC_RF_SET_RX_FREQ             0x49580
#define PC_RF_CLEAR_GAIN              0x495d8
#define PC_RF_SET_POWER               0x49660
#define PC_RF_SET_WIDTH               0x49ba8
#define PC_RF_ANALOG                  0x4ca18
#define PC_RF_DIGITAL                 0x4c8a8
#define PC_RF_CLEAR_OUTPUTS           0x4ad64
#define PC_RF_WRITE                   0x47ef0
#define PC_RF_ALT_WRITE               0x47e00
#define PC_RF_ALT_DIGITAL             0x48a8c
#define PC_RF_ALT_ANALOG              0x48a04
#define PC_RF_ALT_FINISH_MODE         0x48740
#define PC_RF_SCRIPT_SPECIAL          0x47cb4

/* Audio and pins */
#define PC_AUDIO_CLEAR_GATE0          0x46f94
#define PC_AUDIO_CLEAR_GATE1          0x46fa8
#define PC_AUDIO_NOOP                 0x46fbc
#define PC_AUDIO_CLEAR_GATE2          0x46fc0
#define PC_AUDIO_CLEAR_GATE3          0x46fd4
#define PC_AUDIO_OUTPUT_ON            0x46fe8
#define PC_AUDIO_OUTPUT_OFF           0x4700c
#define PC_AUDIO_SET_FLAGS            0x4703c
#define PC_AUDIO_CLEAR_FLAGS          0x4708c
#define PC_AUDIO_SET_AUX_FLAGS        0x470dc
#define PC_AUDIO_CLEAR_AUX_FLAGS      0x47118
#define PC_AUDIO_RX_PRESET            0x47168
#define PC_AUDIO_SET_TX_PAIR0         0x47230
#define PC_AUDIO_SET_TX_PAIR1         0x47244
#define PC_AUDIO_SET_RX_PAIR0         0x47258
#define PC_AUDIO_SET_RX_PAIR1         0x4726c
#define PC_AUDIO_APPLY_TX             0x47280
#define PC_AUDIO_APPLY_RX             0x47318
#define PC_AUDIO_SELECT_RX            0x473b0
#define PC_AUDIO_SELECT_TX            0x474b0
#define PC_AUDIO_BLOCKED_PRESET       0x47610
#define PC_AUDIO_SET_GATE0            0x47aa4
#define PC_AUDIO_SET_GATE1            0x47ac8
#define PC_AUDIO_SET_GATE2            0x47af0
#define PC_AUDIO_SET_GATE3            0x47b20
#define PC_PIN_WRITE                  0x47d80
#define PC_AUDIO_STREAM               0x4764c
#define PC_AUDIO_STREAM_MAP           0x5ad70
#define PC_AUDIO_TX_PREPARE           0x999d0
#define PC_AUDIO_GATE1_PREPARE        0x997d0
#define PC_AUDIO_GATE1_FINISH         0x999b8
#define PC_GPIO_WRITE                 0xa8ae8
#define PC_RF_ALT_PIN_WRITE           0x49454
#define PC_RF_PIN_WRITE               0x493c8
#define PC_DEVICE_OPEN                0x9e748
#define PC_DEVICE_CLOSE               0x9e818
#define PC_DEVICE_CONTROL             0x9e8fc
#define PC_DEVICE_CALLBACK            0x9e924
#define PC_AUDIO_OUTPUT_CALLBACK      0x46e30

/* Indicators (logical output numbers only) */
#define PC_IND_TICK                   0x47b54
#define PC_IND_FLASH                  0x47be8
#define PC_IND_OFF                    0x4833c
#define PC_IND_OUTPUT0                0x483a4
#define PC_IND_OUTPUT1                0x483cc
#define PC_IND_OUTPUT1_ALIAS1         0x483f4
#define PC_IND_OUTPUT1_ALIAS2         0x483f8
#define PC_IND_BOTH_500               0x483fc
#define PC_IND_OUTPUT0_250            0x4841c
#define PC_IND_OUTPUT0_250_ALIAS      0x48438
#define PC_IND_BOTH                   0x4843c
#define PC_IND_OUTPUT0_500            0x4846c
#define PC_IND_OUTPUT0_200            0x48488
#define PC_IND_OUTPUT1_200            0x484a4
#define PC_IND_PULSE                  0x482bc
#define PC_PULSE_STOP                 0x98f2c
#define PC_PULSE_CONFIGURE            0x98e7c
#define PC_PULSE_START                0x98ee0

#endif

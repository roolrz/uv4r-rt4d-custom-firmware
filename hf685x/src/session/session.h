#ifndef HF685X_SESSION_H
#define HF685X_SESSION_H
#include "router.h"
#include "scan.h"
#include "codeplug.h"
#include "channel_profile.h"
#include "nv.h"

typedef struct { uint32_t source,length; } PromptPart;

typedef struct {
    void (*serial)(const uint8_t *,unsigned);
    void (*module_output)(const uint8_t *,unsigned);
    void (*roundtrip)(const uint8_t *,uint8_t *);
    uint8_t module_record[96],module_fields[16];
    uint8_t selected,dirty,dual;
    uint16_t width,counter,mode_word,first,second,selector,encoding,subtype,output,scale_b;
    uint32_t data_word,frequency,buffer;
    uint8_t catalog[436],*samples;
    size_t capacity;
    uint8_t *extra; /* optional 3240-byte table at 0x42c672 */
    void (*queue)(unsigned,const uint8_t *,unsigned);
    uint8_t bank[2][1194],action[32],action_size,active_a,active_b;
    uint16_t signed_level[2],live_word[2],live_scale;
} ParameterRecords;

typedef struct Session {
    ParameterRecords *records;
    uint16_t frame_active,carrier_notice;
    uint8_t link_record[36],codec_input[4],codec_pair[4][2];
    uint8_t data_default,config_mode,config_option;
    uint16_t profile_words[5],band_values[2][2];
    Router *router;
    Scan scan;
    void (*post)(const uint8_t *message,unsigned size);
    const Codeplug *book;
    ChannelProfile *profile;
    NvStore *store;
    int profile_result,storage_result;
    uint8_t *global_record; /* optional 26-byte runtime GLOBAL snapshot */
    uint16_t active,requested,primary,secondary,zone_copy,deferred_id;
    uint32_t receiver_timer,alert_timer,monitor_timer;
    uint16_t prompt_repeat,part_count,part_total,part_index;
    uint16_t tone_started,frequency,duration;
    uint32_t prompt_timer;
    uint8_t prompt_queue[10],startup_phase;
    uint32_t tone_level;
    uint8_t live_levels[20],aux_data[9],aux_request[9],debug_mode;
    uint16_t reg125;
    PromptPart parts[64];
    uint8_t prompt_override,prompt_busy,prompt_pending,prompt_blocked;
    uint8_t receiver_flag,monitor_flag;
    uint8_t state,alert,monitor,monitor_state,receiver,secondary_flag;
    uint8_t setting,zone,position,muted,transition,alternate,reselect;
    uint8_t channel_flag,previous,previous_kind,reply_kind,current_kind;
    uint8_t ready,protocol,attempt_phase,indicator,analog_indicator;
    uint32_t previous_id,reply_id,current_id,other_id,attempts,timer;
    uint8_t release_mode,release_state;
    uint32_t resume_token,saved_token,other_token,release_timer,thread;
    uint8_t slot_state,resume_ready,retry,policy,option_enabled,option;
    uint8_t parameter,call_option,priority,progress,power_guard;
    uint16_t schedule_count,scanning,scan_flags,power_value,power_table[3];
    uint32_t target,packed_link_id;
    uint16_t stored_channel;
    uint8_t link_flag,link_phase,link_slot;
    uint8_t *editable; /* writable alias of book->config */
    uint8_t global_audio[4],audio_params[18],codec_mode,codec_bank,ref_select;
    uint8_t option135c,option147,level_ref[2][2],gain_step;
    uint16_t audio_rx,audio_tx,level_a,level_b,gain_word,bank_gain[2];
    uint8_t slot_flags[2],codec[184],option139,option146;
    uint16_t codec_levels[4],option_flags,option_pair[2],pair_buffer[2];
    /* Distinct caller-owned input and output buffers for 0x69504. */
    const uint8_t *data_payload;
    uint8_t *data_message;
    size_t data_capacity;
    uint16_t data_size;
    uint8_t data_mode,data_options[2],data_sequence,data_tag;
    uint8_t data_state,data_saved;
    uint8_t deferred[192],outgoing[255];
    uint8_t link_checks,link_tries,channel_mode,primary_pending,flag_d3;
    uint16_t link_zone,link_position;
    uint8_t audio_option,analog_enabled,analog_level,silent,tx_option,level,hold;
    uint8_t retry_data,received_color,slot_seen[3],deferred_data,saved_indication[195];
    uint8_t digital_level,slot_policy,group_count;
    uint16_t samples[2][7];
    uint8_t ref_extra[4],ref_secondary[6],second_reference,item_active,test_option;
    uint8_t sleep_override,sleep_offset,sleep_level;
    uint32_t sleep_interval;
    uint8_t sample_status,board_id,global_variant[2],custom_count;
    uint16_t custom_tones[10][2];
    uint8_t *text_table; /* optional 32 x 62 byte snapshot */
    uint32_t group_ids[64];
    uint8_t ack_message[71],ack_pending,ack_tag,received_sequence;
    uint16_t sync_a,sync_b;
    uint32_t lead_time,data_address,saved_data;
    uint16_t phase_index,phases[2],phase_mode,level_limit[4];
    uint8_t sample_pending,block_kind,tone_option;
    uint8_t short_block[9],long_block[160],test_bytes[10];
    uint32_t above;
    uint8_t below,carrier,low_band,sleep_enabled,dual_sleep;
} Session;
void session_apply_level(Session *,unsigned);
unsigned session_squelch(Session *,unsigned,unsigned,unsigned);
void session_sample(Session *);
void session_idle(Session *);
int session_action(Session *,unsigned,const uint8_t *,unsigned);
int session_serial(Session *,unsigned,const uint8_t *,unsigned);
int session_internal(Session *,unsigned,const uint8_t *,unsigned);

/* Local controller boundary. Returns zero if another service owns the message. */
uint32_t decimal_id(uint32_t packed);
void prompt_tick(Session *);
void prompt_unmute(Session *);
void prompt_stop(Session *,unsigned);
int prompt_speech(Session *,const uint8_t *,unsigned);
void prompt_request(Session *,unsigned);
void session_prompt(Router *,unsigned);
void session_start_channel(Session *);
void session_dual_watch(Session *);
void session_mode_notice(Session *);
void session_mode_restore(Router *);
int session_restore_power(Session *);
unsigned session_zone_channel(Session *,unsigned,unsigned);
void session_reset_link(Router *);
void session_close_output(Session *);
void session_carrier_notice(Session *,unsigned);
void session_stop_receiver(Session *);
void session_clear_alert(Session *);
void session_result(Session *,unsigned,unsigned,unsigned);
void session_end_notice(Router *,unsigned,unsigned);
void session_end(Router *,unsigned,unsigned);
void session_datagram_ack(Session *,unsigned,unsigned,unsigned);
void session_post_data(Session *,unsigned,unsigned);
void session_confirm(Session *,unsigned,unsigned);
void session_link_retry(Session *);
void session_control_status(Session *,unsigned,unsigned,unsigned);
int session_resume(Session *);
int session_query(Session *,unsigned);
void session_save_contacts(Session *);
void session_save_config(Session *,unsigned,unsigned,unsigned,unsigned);
int channel_frequency(unsigned,unsigned);
int session_directory(Session *,unsigned,const uint8_t *,unsigned);
int session_tune(Session *,unsigned, uint8_t *,unsigned);
int session_channel_edit(Session *,unsigned,const uint8_t *,unsigned);
void session_enter_records(Session *);
void session_load_timers(Session *,unsigned);
int session_radio_settings(Session *,unsigned,uint8_t *,unsigned);
int session_tables(Session *,unsigned,const uint8_t *,unsigned);
int session_records(Session *,unsigned,const uint8_t *,unsigned);
int session_options(Session *,unsigned,const uint8_t *,unsigned);
int session_control(Session *,unsigned,const uint8_t *,unsigned);
void session_call_control(Session *,unsigned);
void session_empty_notice(Session *,unsigned,unsigned);
void session_call_result(Session *,unsigned,int);
void session_load_link(Session *,unsigned);
void session_resume_watch(Session *);
void session_watch_request(Session *,unsigned);
void session_clear_inhibit(Session *);
void session_analog_config(Session *);
void session_apply_profile(Session *,unsigned,unsigned);
void session_signal(Session *,unsigned);
void session_duration(Session *);
void session_timeout(Session *,unsigned);
void session_primary(Session *);
void session_schedule(Session *);
int session_event(Session *,unsigned,const uint8_t *,unsigned);
void session_dispatch(Session *,unsigned selector,unsigned argument);
int session_auxiliary(Session *,unsigned,unsigned,const uint8_t *,unsigned);
int session_message(Session *,uint8_t *message,size_t size,uint32_t guest_address);
#endif

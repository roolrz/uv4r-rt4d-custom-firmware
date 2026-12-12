OUTPUT_ARCH(arm)
ENTRY(vectors)
uart_checksum = frame_checksum;
__aeabi_idiv = 0x27ed0;
L_3f698 = sample_mean;
L_3f6d0 = remove_bias;
L_3f710 = pool_reset;
L_3f740 = pool_take;
L_3f788 = pool_return;
irq_save = 0x109f8;
irq_restore = 0x10a08;
get_ticks = 0x9e464;
sem_take = 0x9eba4;
sem_give = 0x9ec90;
frame_alloc = 0xa09fc;
frame_log = 0xa03e8;
frame_copy = 0xae510;
L_3e55c = frame_ready;
route_message = 0x33974;
__aeabi_uidivmod = 0x27eb0;
__aeabi_idivmod = 0x27ff8;
L_3e71c = frame_push;
L_3e840 = frame_take;
L_15940 = fixed_add;
L_159fc = fixed_reverse_sub;
L_15ac4 = fixed_product;
L_15b08 = fixed_ratio;
L_15ba0 = fixed_greater;
L_15c04 = fixed_less;
L_15c68 = sample_lookup;
L_15c88 = sample_interp;
L_15cdc = sample_offset;
L_16730 = quotient16;
L_16f54 = copy_samples;
L_16ff8 = fill_samples;
L_255e4 = bits_pack;
L_25614 = bits_unpack;
L_10a88 = codec_analyze;
L_10c34 = codec_encode;
L_10d00 = encoder_control;
L_10d10 = encoder_mode;
codec_convert = 0x1d988;
codec_filter_init = 0x172d4;
L_10d1c = encoder_set;
L_10d60 = encoder_get;
L_10d7c = encoder_parameters;
L_10e40 = encoder_level;
L_10e4c = encoder_size;
L_10e54 = encoder_init;
L_110f4 = codec_report;
L_11148 = codec_decode;
L_11228 = decoder_control;
L_11238 = decoder_mode;
L_11244 = decoder_get;
L_11260 = decoder_set;
L_112a0 = decoder_parameters;
L_112c4 = decoder_size;
L_112d0 = decoder_init;
codec_spectrum = 0x1f964;
codec_measure = 0x19eb4;
codec_features = 0x1b390;
codec_track = 0x1bb38;
codec_adjust = 0x17064;
codec_pack = 0x11384;
codec_unpack = 0x1168c;
codec_synthesize = 0x20ecc;
codec_class = 0x196f0;
codec_set = 0x19cac;
codec_parameters = 0x216a0;
codec_state_init = 0x20e74;
L_15840 = voice_divide;
L_15890 = divide_clamped;
L_158ec = divide_signed;
L_15f3c = voice_root;
L_260f4 = voice_best;
L_2628c = smooth_errors;
L_262cc = voice_reference;
L_26370 = voice_decode;
L_26b44 = voice_report;
L_26c10 = voice_enabled;
L_26c18 = voice_layout;
L_26cc8 = voice_init;
L_26cf0 = voice_encode;
L_26e14 = voice_correct_rotation;
L_26ebc = voice_correct;
L_27068 = voice_weak_bits;
L_271f8 = voice_combinations;
L_272a8 = voice_single_flips;
L_27334 = voice_distance;
L_26f88 = append_parity;
L_26ff8 = voice_interleave;
L_27030 = voice_deinterleave;
L_27388 = voice_whiten;
L_2d39c = post_empty;
L_3071c = post_payload;
frame_fill = 0xae76c;
alloc_failure = 0x967f0;
slot_one = 0x4e438;
slot_five = 0x4e434;
slot_five_prepare = 0x45c00;
mq_recv = 0x9f81c;
mq_send = 0x9f73c;
app_dispatch = 0x8598c;
msg_900 = 0x46480;
msg_700 = 0x4e43c;
message_release = 0xa0a6c;
ccl_dispatch = 0x3b248;
sp_dispatch = 0x70eb8;
key_dispatch = 0x4d9d4;
L_3f5c0 = process_message;
L_3f5f4 = process_ccl;
L_3f610 = process_sp;
L_3f62c = process_key;
L_7e9c4 = worker_sp;
L_7e9fc = worker_msgproc;
L_7ea34 = worker_ccl;
L_7ea6c = worker_app;
L_7eaa4 = worker_atc;
L_7eadc = worker_key;
L_7eb14 = worker_flag;
L_7eb24 = queue_lookup;
L_7eb60 = queue_post;
L_7eb88 = create_sp;
L_7ec14 = create_msgproc;
L_7eca0 = create_ccl;
L_7ed2c = create_app;
L_7edb8 = create_atc;
L_7ee44 = create_key;
L_7eed0 = select_region;
L_7ef28 = start_services;
mq_init = 0x9f698;
thread_new = 0xa15f8;
thread_start = 0xa18cc;
init_40084 = 0x40084;
init_40118 = 0x40118;
init_4019c = 0x4019c;
init_40200 = 0x40200;
init_40260 = 0x40260;
init_47cf4 = 0x47cf4;
init_483f8 = 0x483f8;
init_484c4 = 0x484c4;
init_4cab8 = stream_init;
L_4cab8 = stream_init;
set_rx_callback = 0x9e918;
event_init = 0x9f01c;
event_send = 0x9f050;
event_wait = 0x9f158;
L_4cb00 = stream_reset;
L_4cbf8 = serial_parse;
L_4cb44 = serial_close;
serial_debug = 0x40678;
L_40364 = standard_ready;
wrapped_ready = 0x403d8;
find_device = 0x9e604;
device_read = 0x9e87c;
device_write = 0x9e8bc;
ring_new = 0xaa524;
L_4d0d0 = serial_task;
L_4d150 = serial_init;
L_4d1c0 = serial_feed;
L_4d204 = serial_read;
L_4d234 = serial_write;
L_4d260 = serial_send;
L_aa1c4 = ring_used;
L_aa224 = ring_put;
L_aa304 = ring_force;
L_aa448 = ring_take;
init_4d150 = serial_init;
init_4d8cc = 0x4d8cc;
init_7f290 = 0x7f290;
init_94430 = 0x94430;
init_9873c = 0x9873c;
init_9c260 = 0x9c260;
L_a848c = find_storage;
L_a84dc = discover_partitions;
compare_names = 0xafe8c;
record_alloc = 0xae374;
record_free = 0xae394;
record_resize = 0xaf1c4;
L_11a9c = codec_get;
L_11aa4 = codec_version;
L_11aac = codec_control;
L_11c18 = codec_configure;
L_1d41c = codec_filter;
L_1d52c = codec_condition;
L_16cd4 = normalize_samples;
L_23f90 = fft_headroom;
L_23fc8 = fft_reorder;
L_24024 = fft_first;
L_24118 = fft_stage;
L_2431c = fft_transform;
L_276e8 = dsp_table_init;
L_29614 = atc_channel;
L_29b40 = atc_monitor;
L_29bd4 = atc_channel_mode;
L_29c8c = atc_power_save;
read_flash = 0x8e54c;
save_record = 0x3f084;
check_record = 0x27a40;
record_status = 0x277d4;
report_unavailable = 0x48564;
copy_product = 0xaff9c;
packet_sum = 0x404cc;
prepare_output = 0x277f8;
L_27b20 = load_reference;
L_27b5c = load_candidate;
L_3ec44 = find_record;
L_3eccc = send_service_frame;
L_3ef78 = unavailable_frame;
L_3f098 = read_record;
L_3f1c8 = init_3f1c8;
L_9dc68 = env_read;
env_mark = 0x9c74c;
env_large = 0x9c980;
env_lock = 0x9dd18;
env_unlock = 0x9dd28;
env_log = 0x9dd34;
L_9c2ec = env_state;
L_9c41c = env_cache;
L_9c614 = env_next;
L_9caa8 = env_entry;
L_9d794 = read_setting;
L_9dbf8 = env_crc;
env_strlen = 0xafe2c;
L_9c32c = env_update_end;
env_bad_crc = 0x9dd34;
L_9c3b4 = env_sector_next;
L_9c514 = env_match;
L_9c870 = env_lookup;
L_9cc1c = env_sector;
L_9d314 = env_visit;
SECTIONS {
    .text 0x10000 : { *(.text) }
    .kernels 0x105e8 : {
        *(.text.filter_block .text.fir .text.center)
    }
    .rom_10870 0x10870 : { *(.rom_10870) }
    .codec_analyze 0x10a88 : { *(.text.codec_analyze) }
    .codec_encode 0x10c34 : { *(.text.codec_encode) }
    .encoder_control 0x10d00 : { *(.text.encoder_control) }
    .encoder_mode 0x10d10 : { *(.text.encoder_mode) }
    .encoder_set 0x10d1c : { *(.text.encoder_set) }
    .encoder_get 0x10d60 : { *(.text.encoder_get) }
    .encoder_parameters 0x10d7c : { *(.text.encoder_parameters) }
    .encoder_level 0x10e40 : { *(.text.encoder_level) }
    .encoder_size 0x10e4c : { *(.text.encoder_size) }
    .encoder_init 0x10e54 : { *(.text.encoder_init) }
    .codec_report 0x110f4 : { *(.text.codec_report) }
    .codec_decode 0x11148 : { *(.text.codec_decode) }
    .decoder_control 0x11228 : { *(.text.decoder_control) }
    .decoder_mode 0x11238 : { *(.text.decoder_mode) }
    .decoder_get 0x11244 : { *(.text.decoder_get) }
    .decoder_set 0x11260 : { *(.text.decoder_set) }
    .decoder_parameters 0x112a0 : { *(.text.decoder_parameters) }
    .decoder_size 0x112c4 : { *(.text.decoder_size) }
    .decoder_init 0x112d0 : { *(.text.decoder_init) }
    .rom_11384 0x11384 : { *(.rom_11384) }
    .codec_get 0x11a9c : { *(.text.codec_get) }
    .codec_version 0x11aa4 : { *(.text.codec_version) }
    .codec_control 0x11aac : { *(.text.codec_control) }
    .codec_configure 0x11c18 : { *(.text.codec_configure) }
    .rom_11cb8 0x11cb8 : { *(.rom_11cb8) }
    .voice_divide 0x15840 : { *(.text.voice_divide) }
    .divide_clamped 0x15890 : { *(.text.divide_clamped) }
    .divide_signed 0x158ec : { *(.text.divide_signed) }
    .rom_15940 0x15940 : { *(.rom_15940) }
    .fixed_add 0x15940 : { *(.text.fixed_add) }
    .fixed_reverse_sub 0x159fc : { *(.text.fixed_reverse_sub) }
    .limit 0x15ac0 : { LONG(0x7fff) } /* Shared with 0x15840 and 0x158ec. */
    .fixed_product 0x15ac4 : { *(.text.fixed_product) }
    .fixed_ratio 0x15b08 : { *(.text.fixed_ratio) *(.text.align_mantissa) }
    .fixed_greater 0x15ba0 : { *(.text.fixed_greater) }
    .fixed_less 0x15c04 : { *(.text.fixed_less) *(.text.normalize) }
    .sample_lookup 0x15c68 : { *(.text.sample_lookup) }
    .sample_interp 0x15c88 : { *(.text.sample_interp) *(.text.interpolate) }
    .sample_offset 0x15cdc : { *(.text.sample_offset) }
    .rom_15d38 0x15d38 : { *(.rom_15d38) }
    .voice_root 0x15f3c : { *(.text.voice_root) }
    .rom_15fe8 0x15fe8 : { *(.rom_15fe8) }
    .quotient16 0x16730 : { *(.text.quotient16) }
    .rom_167d0 0x167d0 : { *(.rom_167d0) }
    .normalize_samples 0x16cd4 : { *(.text.normalize_samples) }
    .rom_16d4c 0x16d4c : { *(.rom_16d4c) }
    .copy_samples 0x16f54 : { *(.text.copy_samples) }
    .fill_samples 0x16ff8 : { *(.text.fill_samples) }
    .rom_17064 0x17064 : { *(.rom_17064) }
    .codec_filter 0x1d41c : { *(.text.codec_filter) }
    .codec_condition 0x1d52c : { *(.text.codec_condition) }
    .rom_1d5bc 0x1d5bc : { *(.rom_1d5bc) }
    .fft_headroom 0x23f90 : { *(.text.fft_headroom) }
    .fft_reorder 0x23fc8 : { *(.text.fft_reorder) }
    .fft_first 0x24024 : { *(.text.fft_first) }
    .fft_stage 0x24118 : { *(.text.fft_stage) }
    .fft_transform 0x2431c : { *(.text.fft_transform) }
    .rom_24420 0x24420 : { *(.rom_24420) }
    .bits_pack 0x255e4 : { *(.text.bits_pack) }
    .bits_unpack 0x25614 : { *(.text.bits_unpack) }
    .rom_25650 0x25650 : { *(.rom_25650) }
    .best 0x260f4 : { *(.text.voice_best) *(.text.weight32 .text.blend_error*) }
    .smooth 0x2628c : { *(.text.smooth_errors) }
    .reference 0x262cc : { *(.text.voice_reference) }
    .decode 0x26370 : {
        *(.text.voice_decode)
        *(.text.divide_magnitude .text.normalize_soft .text.decode_groups* .text.headroom .text.shift_by)
    }
    .rom_26b44 0x26b44 : { *(.rom_26b44) }
    .report 0x26b44 : { *(.text.voice_report) }
    .rom_26b90 0x26b90 : { *(.rom_26b90) }
    .enabled 0x26c10 : { *(.text.voice_enabled) }
    .rom_26c18 0x26c18 : { *(.rom_26c18) }
    .voice_layout 0x26c18 : { *(.text.voice_layout) }
    .voice_init 0x26cc8 : { *(.text.voice_init) }
    .voice_encode 0x26cf0 : { *(.text.voice_encode) }
    .rom_26e14 0x26e14 : { *(.rom_26e14) }
    .correct_rotation 0x26e14 : { *(.text.voice_correct_rotation) }
    .correct 0x26ebc : { *(.text.voice_correct) }
    .rom_26f88 0x26f88 : { *(.rom_26f88) }
    .append_parity 0x26f88 : { *(.text.append_parity) }
    .voice_interleave 0x26ff8 : { *(.text.voice_interleave) }
    .voice_deinterleave 0x27030 : { *(.text.voice_deinterleave) }
    .rom_27068 0x27068 : { *(.rom_27068) }
    .weak 0x27068 : { *(.text.voice_weak_bits) *(.text.hard_bits) }
    .combinations 0x271f8 : { *(.text.voice_combinations) }
    .singles 0x272a8 : { *(.text.voice_single_flips) }
    .rom_27334 0x27334 : { *(.rom_27334) }
    .distance 0x27334 : { *(.text.voice_distance) }
    .rom_27388 0x27388 : { *(.rom_27388) }
    .voice_whiten 0x27388 : { *(.text.voice_whiten) }
    .rom_273dc 0x273dc : { *(.rom_273dc) }
    .dsp_table_init 0x276e8 : { *(.text.dsp_table_init) }
    .rom_277d4 0x277d4 : { *(.rom_277d4) }
    .load_reference 0x27b20 : { *(.text.load_reference) }
    .load_candidate 0x27b5c : { *(.text.load_candidate) }
    .rom_27b98 0x27b98 : { *(.rom_27b98) }
    .atc_channel 0x29614 : { *(.text.atc_channel) }
    .rom_29734 0x29734 : { *(.rom_29734) }
    .atc_monitor 0x29b40 : { *(.text.atc_monitor) }
    .atc_channel_mode 0x29bd4 : { *(.text.atc_channel_mode) }
    .atc_power_save 0x29c8c : { *(.text.atc_power_save) }
    .rom_29d3c 0x29d3c : { *(.rom_29d3c) }
    .empty 0x2d39c : { *(.text.post_empty) }
    .rom_2d3fc 0x2d3fc : { *(.rom_2d3fc) }
    .payload 0x3071c : { *(.text.post_payload) }
    .rom_307d4 0x307d4 : { *(.rom_307d4) }
    ASSERT(post_empty == 0x2d39c && post_payload == 0x3071c, "queue adapter moved")
    .checksum 0x33750 : { *(.text.frame_checksum) }
    .rom_33804 0x33804 : { *(.rom_33804) }
    .frame_ready 0x3e55c : { *(.text.frame_ready) }
    .rom_3e5c0 0x3e5c0 : { *(.rom_3e5c0) }
    .push_frame 0x3e71c : { *(.text.frame_push) *(.text.compact_samples) }
    .take_frame 0x3e840 : { *(.text.frame_take) }
    .frame_task 0x3e904 : { *(.text.frame_rx_task) }
    .rom_3ea08 0x3ea08 : { *(.rom_3ea08) }
    .find_record 0x3ec44 : { *(.text.find_record) }
    .send_service_frame 0x3eccc : { *(.text.send_service_frame) }
    .rom_3ed04 0x3ed04 : { *(.rom_3ed04) }
    .unavailable_frame 0x3ef78 : { *(.text.unavailable_frame) }
    .rom_3effc 0x3effc : { *(.rom_3effc) }
    .read_record 0x3f098 : { *(.text.read_record) }
    .rom_3f0e0 0x3f0e0 : { *(.rom_3f0e0) }
    .init_3f1c8 0x3f1c8 : { *(.text.init_3f1c8) }
    .rom_3f2ec 0x3f2ec : { *(.rom_3f2ec) }
    .process_message 0x3f5c0 : { *(.text.process_message) }
    .process_ccl 0x3f5f4 : { *(.text.process_ccl) }
    .process_sp 0x3f610 : { *(.text.process_sp) }
    .process_key 0x3f62c : { *(.text.process_key) }
    .uart 0x3f648 : { *(.text.uart_receive) }
    .mean 0x3f698 : { *(.text.sample_mean) }
    .bias 0x3f6d0 : { *(.text.remove_bias) }
    .reset_pool 0x3f710 : { *(.text.pool_reset) }
    .take 0x3f740 : { *(.text.pool_take) }
    .release 0x3f788 : { *(.text.pool_return) }
    .rom_3f7e4 0x3f7e4 : { *(.rom_3f7e4) }
    .standard 0x40364 : { *(.text.standard_ready) }
    .rom_403d8 0x403d8 : { *(.rom_403d8) }
    .stream_init 0x4cab8 : { *(.text.stream_init) }
    .rom_4cb00 0x4cb00 : { *(.rom_4cb00) }
    .reset_stream 0x4cb00 : { *(.text.stream_reset) }
    .rom_4cb44 0x4cb44 : { *(.rom_4cb44) }
    .close_stream 0x4cb44 : { *(.text.serial_close) }
    .rom_4cbf8 0x4cbf8 : { *(.rom_4cbf8) }
    .parse 0x4cbf8 : { *(.text.serial_parse) *(.text.standard_frames) *(.text.deliver) *(.text.standard_length) }
    .rom_4d0d0 0x4d0d0 : { *(.rom_4d0d0) }
    .serial_task 0x4d0d0 : { *(.text.serial_task) }
    .serial_init 0x4d150 : { *(.text.serial_init) }
    .serial_feed 0x4d1c0 : { *(.text.serial_feed) }
    .serial_read 0x4d204 : { *(.text.serial_read) }
    .serial_write 0x4d234 : { *(.text.serial_write) }
    .serial_send 0x4d260 : { *(.text.serial_send) }
    .rom_4d320 0x4d320 : { *(.rom_4d320) }
    .filter 0x5079c : { *(.text.rx_filter) *(.text.phase_error) }
    .rom_50950 0x50950 : { *(.rom_50950) }
    .sync 0x52ac8 : {
        *(.text.detect_sync) *(.text.sync_groups)
        *(.rodata.*)
    }
    .rom_52eec 0x52eec : { *(.rom_52eec) }
    .worker_sp 0x7e9c4 : { *(.text.worker_sp) }
    .worker_msgproc 0x7e9fc : { *(.text.worker_msgproc) }
    .worker_ccl 0x7ea34 : { *(.text.worker_ccl) }
    .worker_app 0x7ea6c : { *(.text.worker_app) }
    .worker_atc 0x7eaa4 : { *(.text.worker_atc) }
    .worker_key 0x7eadc : { *(.text.worker_key) }
    .worker_flag 0x7eb14 : { *(.text.worker_flag) }
    .queue_lookup 0x7eb24 : { *(.text.queue_lookup) }
    .queue_post 0x7eb60 : { *(.text.queue_post) }
    .create_sp 0x7eb88 : { *(.text.create_sp) }
    .create_msgproc 0x7ec14 : { *(.text.create_msgproc) }
    .create_ccl 0x7eca0 : { *(.text.create_ccl) }
    .create_app 0x7ed2c : { *(.text.create_app) }
    .create_atc 0x7edb8 : { *(.text.create_atc) }
    .create_key 0x7ee44 : { *(.text.create_key) }
    .select_region 0x7eed0 : { *(.text.select_region) }
    .start_services 0x7ef28 : { *(.text.start_services) *(.text.publish) }
    .rom_7f0a0 0x7f0a0 : { *(.rom_7f0a0) }
    .env_state 0x9c2ec : { *(.text.env_state) }
    .rom_9c32c 0x9c32c : { *(.rom_9c32c) }
    .env_update_end 0x9c32c : { *(.text.env_update_end) }
    .rom_9c3b4 0x9c3b4 : { *(.rom_9c3b4) }
    .env_sector_next 0x9c3b4 : { *(.text.env_sector_next) }
    .rom_9c400 0x9c400 : { *(.rom_9c400) }
    .env_cache 0x9c41c : { *(.text.env_cache) }
    .rom_9c514 0x9c514 : { *(.rom_9c514) }
    .env_match 0x9c514 : { *(.text.env_match) }
    .rom_9c57c 0x9c57c : { *(.rom_9c57c) }
    .env_next 0x9c614 : { *(.text.env_next) }
    .rom_9c74c 0x9c74c : { *(.rom_9c74c) }
    .env_lookup 0x9c870 : { *(.text.env_lookup) }
    .rom_9c980 0x9c980 : { *(.rom_9c980) }
    .env_entry 0x9caa8 : { *(.text.env_entry) }
    .rom_9cc1c 0x9cc1c : { *(.rom_9cc1c) }
    .env_sector 0x9cc1c : { *(.text.env_sector) }
    .rom_9ce90 0x9ce90 : { *(.rom_9ce90) }
    .env_visit 0x9d314 : { *(.text.env_visit) }
    .rom_9d3d0 0x9d3d0 : { *(.rom_9d3d0) }
    .read_setting 0x9d794 : { *(.text.read_setting) }
    .rom_9d83c 0x9d83c : { *(.rom_9d83c) }
    .env_crc 0x9dbf8 : { *(.text.env_crc) }
    .rom_9dc30 0x9dc30 : { *(.rom_9dc30) }
    .env_read 0x9dc68 : { *(.text.env_read) }
    .rom_9dc88 0x9dc88 : { *(.rom_9dc88) }
    .find_storage 0xa848c : { *(.text.find_storage) }
    .discover 0xa84dc : { *(.text.discover_partitions) }
    .rom_a86a0 0xa86a0 : { *(.rom_a86a0) }
    .ring_used 0xaa1c4 : { *(.text.ring_used) }
    .ring_put 0xaa224 : { *(.text.ring_put) *(.text.append) }
    .ring_force 0xaa304 : { *(.text.ring_force) *(.text.advance) *(.text.start_serial_thread) }
    .ring_take 0xaa448 : { *(.text.ring_take) }
    .rom_aa524 0xaa524 : { *(.rom_aa524) }
    ASSERT(find_storage == 0xa848c && discover_partitions == 0xa84dc, "partition search moved")
    ASSERT(frame_push == 0x3e71c && frame_take == 0x3e840, "frame input moved")
    ASSERT(frame_rx_task == 0x3e904 && uart_receive == 0x3f648, "task or UART moved")
    ASSERT(rx_filter == 0x5079c, "filter moved")
    ASSERT(frame_checksum == 0x33750, "checksum moved")
    ASSERT(detect_sync == 0x52ac8, "sync detector moved")
    INCLUDE src/memory.ld
}

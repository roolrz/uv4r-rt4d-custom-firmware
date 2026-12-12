#include "session.h"
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BASE=0x42591e, PACKET=0x500000, STACK=0x600000, END=0x8000 };
#ifdef ARM_ORACLE
#include "at_arm.h"
#else
static uint8_t ram[0x700000];
#endif
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static unsigned cases,trial,seen,count,entry,seed=1871;
#ifdef ARM_ORACLE
#define kind entry
#endif
enum { MAX_EFFECTS=128 };
static struct Effect { U target,a,b,c,d; } logbook[MAX_EFFECTS];
#ifndef ARM_ORACLE
#define CHECK(x) do { if(!(x)){fprintf(stderr,"entry %x trial %u pc %x call %u/%u line %d %s\n",entry,trial,cpu.pc,seen,count,__LINE__,#x);exit(1);} } while(0)

#endif
#ifndef ARM_ORACLE
/* Count the dispatches that actually reached route_worker, separately
 * from direct function tests and from the AT input/output observations. */
static struct {
    unsigned count,used,targets[96];
} routes[4][0x2b00];

static void observe_route(unsigned type,unsigned id,unsigned outer)
{
    if(outer>=200 && outer<=222) {
        unsigned bit=1u<<(outer-200);
        if(bit&0x7b7371) { type=2; id=outer; }
        else if(bit&0x48c8e) { type=1; id=outer; }
    }
    if(type<1 || (type>3 && type!=10) || id>=0x2b00) return;
    unsigned row=type==10?3:type-1;
    routes[row][id].count++;
    for(unsigned i=0;i<count;i++) {
        unsigned target=logbook[i].target;
        if(target==DISCARD_MESSAGE || target==TIMER_DELIVERED) continue;
        unsigned j=0;
        while(j<routes[row][id].used && routes[row][id].targets[j]!=target) j++;
        if(j==routes[row][id].used) {
            CHECK(j<96);
            routes[row][id].targets[j]=target;
            routes[row][id].used++;
        }
    }
}
static void export_routes(const char *path)
{
    FILE *f=fopen(path,"w");
    CHECK(f);
    fprintf(f,"type\tid\tcases\tservice_targets\n");
    for(unsigned row=0;row<4;row++) for(unsigned id=0;id<0x2b00;id++) {
        if(!routes[row][id].count) continue;
        fprintf(f,"%u\t0x%x\t%u\t",row==3?10:row+1,id,routes[row][id].count);
        for(unsigned k=0;k<routes[row][id].used;k++)
            fprintf(f,"%s0x%x",k?",":"",routes[row][id].targets[k]);
        fputc('\n',f);
    }
    CHECK(fclose(f)==0);
}
#endif

static ParameterRecords records;
static uint8_t posts[MAX_EFFECTS][3262];
static U device_value(U fn)
{
    if(entry==0xd4 || entry==0xd0) {
        if(fn==0x4c69c) return trial%31==0?65535:(trial*67%101)+256*(trial*23%90);
        if(fn==0x4c658) return trial%3;
    }
    return 0;
}
static U record(U fn,U a,U b,U c,U d)
{

    CHECK(count<MAX_EFFECTS);
    logbook[count++]=(struct Effect){fn,a,b,c,d};
    return device_value(fn);
}

static void post(const uint8_t *p,unsigned n)
{
    CHECK(n<=sizeof posts[0] && count<MAX_EFFECTS);
    unsigned id=p[6]+256u*p[7];
    /* 0x5f17c posts length 13 even when the allocation holds more. */
    unsigned bytes=id==0x1357 && n==13?p[8]+12u:n;
    CHECK(bytes<=sizeof posts[0]);
    memcpy(posts[count],p,bytes);
    record(0x7eb60,id,0,n,bytes);
}
static void post_queue(unsigned dest,const uint8_t *p,unsigned n)
{
    post(p,n);
    logbook[count-1].a=dest;
}
static void serial_output(const uint8_t *p,unsigned n)
{
    CHECK(n<=sizeof posts[0] && count<MAX_EFFECTS);
    memcpy(posts[count],p,n);
    record(0x4d260,0,n,0,0);
}
static void module_output(const uint8_t *p,unsigned n)
{
    serial_output(p,n);
    logbook[count-1].target=0x3eccc;
}
static unsigned failures;
static void roundtrip(const uint8_t *src,uint8_t *dst)
{
    memcpy(dst,src,96);
    if(failures) { dst[95]^=1; failures--; }
}
static U alloc_cursor;
static U allocate_message(U n)
{
    CHECK(n && n<=sizeof posts[0] && alloc_cursor<0x520000);
    if(n==14 && entry==0x1238) memset(ram+alloc_cursor,0,n);
    if(n==22 && entry==0x665) memset(ram+alloc_cursor,trial^0xa5,n);
    if(n==48) memset(ram+alloc_cursor,255,n);
    if(n==192 || n==18) memset(ram+alloc_cursor,0,n);
    unsigned start=alloc_cursor;
    alloc_cursor+=(n+511)&~511u;
    return start;
}
static U next(unsigned n)
{
    seed=seed*1664525u+1013904223u;
    return (seed>>8)%n;
}
static void sync_state(Session *s,int init)
{
#define F(member,addr) do { if(init) write_mem(&cpu,addr,s->member,sizeof s->member); \
    else CHECK(read_mem(&cpu,addr,sizeof s->member)==s->member); } while(0)
    F(board_id,0x400065); F(global_variant[0],0x42daf9); F(global_variant[1],0x42dafa);
    F(custom_count,0x4013cc);
    if(init) memcpy(ram+0x40142a,s->custom_tones,40);
    else CHECK(!memcmp(ram+0x40142a,s->custom_tones,40));
    if(s->text_table) {
        if(init) memcpy(ram+0x42d31a,s->text_table,1984);
        else CHECK(!memcmp(ram+0x42d31a,s->text_table,1984));
    }
    F(ref_extra[0],0x41b6e6); F(ref_extra[1],0x41b6e9); F(ref_extra[2],0x41b6e7); F(ref_extra[3],0x41b6e5);
    F(ref_secondary[0],0x41b6d1); F(ref_secondary[1],0x41b6cf); F(ref_secondary[2],0x41b6cd);
    F(ref_secondary[3],0x41b6d0); F(ref_secondary[4],0x41b6ce); F(ref_secondary[5],0x41b6cc);
    F(second_reference,0x41b712); F(item_active,0x41b6c1); F(test_option,0x417654);
    F(sleep_override,0x41b72b); F(sleep_offset,0x41b72c); F(sleep_level,0x41b6eb);
    F(low_band,0x4176af); F(above,0x41b6e0); F(below,0x42dcf6); F(carrier,0x42591d);
    F(sleep_enabled,0x411bf6); F(dual_sleep,0x4013c9);
    F(phase_index,0x411c04); F(phases[0],0x411c08); F(phases[1],0x411c0a); F(phase_mode,0x4176ac);
    F(sample_pending,0x42dae5); F(router->call_phase,0x41b6ca); F(block_kind,0x41b6c8); F(tone_option,0x422586);
    for(unsigned i=0;i<4;i++) F(level_limit[i],0x425822+2*i);
    for(unsigned i=0;i<9;i++) F(short_block[i],0x42dadb+i);
    for(unsigned i=0;i<10;i++) F(test_bytes[i],0x422818+i);
    if(init) memcpy(ram+0x42db00,s->long_block,160);
    else CHECK(!memcmp(ram+0x42db00,s->long_block,160));
    if(init) memcpy(ram+0x42dba5,s->aux_data,9);
    else if(entry==0x12b1) CHECK(!memcmp(ram+0x42dba5,s->aux_data,9));
    F(sleep_interval,0x42dbb4);
    F(sample_status,0x400d7b);
    for(unsigned i=0;i<7;i++) {
        F(samples[0][i],0x41b704+2*i);
        F(samples[1][i],0x41b6ec+2*i);
    }
    F(debug_mode,0x4176b0); F(reg125,0x400418);
    if(s->records) {
        for(unsigned i=0;i<20;i++) if(i!=1 && i!=11) F(live_levels[i],0x4257fa+i);
        F(records->width,0x417f06); F(records->dual,0x4176a6);
        F(records->counter,0x417974); F(records->mode_word,0x41a020); F(records->data_word,0x41a01c);
        F(records->first,0x417b96); F(records->second,0x417b98); F(records->output,0x41a002);
        F(records->frequency,0x42565c); F(records->selector,0x417f00); F(records->subtype,0x41803a);
        F(records->encoding,0x41a00e); F(records->scale_b,0x401088); F(records->buffer,0x401040);
        F(router->auxiliary,0x4176a9);
        F(records->dirty,0x41b74e);
        F(records->selected,0x41b6cb);
        F(records->active_a,0x4176c0); F(records->active_b,0x41b6c0);
        F(records->live_word[0],0x422d30); F(records->live_word[1],0x422d2e);
        F(records->signed_level[0],0x422580); F(records->signed_level[1],0x4227ac);
        F(records->live_scale,0x401086);
        for(unsigned bank=0;bank<2;bank++) {
            uint8_t *ptr=ram+(bank?0x42e1b3:0x42dcfe);
            if(init) memcpy(ptr,s->records->bank[bank],1194);
            else CHECK(!memcmp(ptr,s->records->bank[bank],1194));
        }
    }
    F(codec_mode,0x4176c2); F(codec_bank,0x4176c1); F(ref_select,0x41b713);
    F(option135c,0x4176a8); F(option147,0x4176bb); F(gain_step,0x400424);
    F(level_ref[0][0],0x4257fb); F(level_ref[0][1],0x425805);
    F(level_ref[1][0],0x41b6ea); F(level_ref[1][1],0x41b6e8);
    F(level_a,0x417652); F(level_b,0x417650);
    F(audio_rx,0x4011c0); F(audio_tx,0x41a00a);
    F(gain_word,0x400422); F(bank_gain[0],0x400d5a); F(bank_gain[1],0x400cd6);
    for(unsigned j=0;j<4;j++) F(global_audio[j],0x42daf5+j);
    if(init) memcpy(ram+0x422c74,s->audio_params,18);
    else CHECK(!memcmp(ram+0x422c74,s->audio_params,18));
    F(slot_flags[0],0x41765e); F(slot_flags[1],0x417662);
    F(option139,0x4176a7); F(option146,0x4176b6);
    F(option_flags,0x401466); F(option_pair[0],0x4176b4); F(option_pair[1],0x4176b2);
    F(pair_buffer[0],0x400d7c); F(pair_buffer[1],0x400d7e);
    for(unsigned i=0;i<4;i++) {
        F(codec_input[i],0x4176b7+i); F(codec_pair[i][0],0x40041a+2*i);
        F(codec_pair[i][1],0x40041b+2*i);
    }
    F(codec_levels[0],0x4227e4); F(codec_levels[1],0x4227b6);
    F(codec_levels[2],0x4227c6); F(codec_levels[3],0x4227c2);
    if(init) memcpy(ram+0x425864,s->codec,184);
    else CHECK(!memcmp(ram+0x425864,s->codec,184));
    F(router->delay,0x4013ca);
    F(channel_mode,0x42dbbd); F(primary_pending,0x41b900); F(flag_d3,0x41b6d3); F(router->ready_a,0x41b71e);
    F(link_checks,0x41b6b9); F(link_tries,0x41b6b8);
    F(link_position,0x41b6bc); F(link_zone,0x41b6be);
    F(config_mode,0x42daeb); F(config_option,0x42daed);
    for(unsigned i=0;i<5;i++) F(profile_words[i],0x4257f0+i*2);
    if(!s->records) for(unsigned i=0;i<2;i++) {
        F(band_values[0][i],0x42dcfe +14+i*2); F(band_values[1][i],0x42e1b3+14+i*2);
    }
    F(digital_level,0x4227ce); F(slot_policy,0x42daec); F(group_count,0x4257ea);
    if(init) memcpy(ram+0x42dbd4,s->group_ids,sizeof s->group_ids);
    F(ack_tag,0x41b72d); F(received_sequence,0x42dae4);
    F(sync_a,0x417876); F(sync_b,0x41787c);
    F(audio_option,0x41b728); F(analog_enabled,0x4013c4); F(analog_level,0x4227d0);
    F(silent,0x41b6fa); F(tx_option,0x4176a5); F(level,0x4013c7); F(hold,0x41b6bb);
    F(retry_data,0x41b72e); F(received_color,0x425861); F(deferred_data,0x41b730);
    F(lead_time,0x42dbcc); if(!init && s->data_payload==s->outgoing) {
        U addr=read_mem(&cpu,0x42dcf8,4);
        CHECK(addr>=0x510000 && addr<alloc_cursor && !memcmp(ram+addr,s->outgoing,s->data_size));
    } else { F(data_address,0x42dcf8); }
    if(!init && s->ack_pending) {
        U addr=read_mem(&cpu,0x42dcf0,4);
        CHECK(addr>=0x510000 && addr<alloc_cursor && !memcmp(ram+addr,s->ack_message,71));
    } else { F(saved_data,0x42dcf0); }
    for(unsigned i=0;i<3;i++) F(slot_seen[i],0x41b731+i);
    F(part_count,0x4225a2); F(part_total,0x4225a4); F(part_index,0x4225a6);
    F(tone_started,0x41765a); F(frequency,0x422584); F(duration,0x417656);
    F(prompt_timer,0x41b6d4); F(tone_level,0x4013d0); F(startup_phase,0x41b6fc);
    if(init) {
        memcpy(ram+0x4225ac,s->parts,sizeof s->parts);
        memcpy(ram+0x42dbc1,s->prompt_queue,10);
    } else {
        CHECK(!memcmp(ram+0x4225ac,s->parts,sizeof s->parts));
        CHECK(!memcmp(ram+0x42dbc1,s->prompt_queue,10));
    }
    F(prompt_repeat,0x4225a0); F(prompt_override,0x41b729); F(prompt_blocked,0x42dcfc);
    F(prompt_busy,0x42dbbf); F(prompt_pending,0x42dbc0); F(router->sleep_flags,0x4013c8);
    F(frame_active,0x417872); F(carrier_notice,0x422594); F(data_default,0x42dcd6);
    F(receiver_timer,0x41b6dc); F(alert_timer,0x41b700); F(monitor_timer,0x41b718);
    F(receiver_flag,0x42dbb1); F(monitor_flag,0x42dcfd);
    F(data_mode,0x4013d4); F(data_options[0],0x4013d5); F(data_options[1],0x4013d6);
    F(data_tag,0x42e1a8); F(data_size,0x425842); F(data_sequence,0x42dbbe);
    if(init) memcpy(ram+0x4257b8,s->link_record,36);
    else CHECK(!memcmp(ram+0x4257b8,s->link_record,36));
    F(data_state,0x4257dc); F(data_saved,0x42dbb0);
    F(analog_indicator,0x4227d1); F(scan.position,0x42ea69); F(scan.list,0x42ea64); F(scan.zone,0x42ea68); F(scan.last,0x42ea6a);
    F(scan.hit,0x42ea6c); F(scan.follow,0x42ea6e); F(scan.tx_rule,0x42ea70);
    F(scan.tx_index,0x42ea72); F(scan.hold,0x42ea74); F(scan.priority_hold,0x42ea76);
    for(unsigned i=0;i<16;i++) F(scan.ids[i],0x42ea78+2*i);
    F(scan.hit_state,0x42ea98); F(scan.cursor,0x41b73d); F(scan.count,0x41b73e);
    F(scan.phase,0x41b73f); F(scan.priority,0x41b740); F(scan.priority_count,0x41b741);
    F(scan.priority_id,0x41b742); F(scan.priority_cursor,0x41b746);
    F(scan.prior_state,0x41b748); F(scan.prior_index,0x41b74a);
    F(scan.remaining,0x41b74c); F(scan.sleep,0x41b6fd);
    for(unsigned i=0;i<23;i++) F(router->timer[i],0x42dcd7+i);
    F(stored_channel,0x42daf2); F(link_phase,0x4257eb); F(link_flag,0x41b72f);
    F(link_slot,0x42585a); F(slot_state,0x42dada); F(resume_ready,0x42dcd5); F(retry,0x41b73c);
    F(policy,0x425858); F(option_enabled,0x4176ae); F(option,0x42dcf7);
    F(parameter,0x42dba4); F(call_option,0x42dba3); F(priority,0x4257e9);
    F(progress,0x41b6e4); F(power_guard,0x41b6ba); F(schedule_count,0x42dbd0);
    F(scanning,0x42ea66); F(scan_flags,0x41765c); F(power_value,0x422d34);
    F(power_table[0],0x4257ee); F(power_table[1],0x4257ec); F(power_table[2],0x425836);
    F(packed_link_id,0x4257b0); F(target,0x425848); F(router->selector,0x42e65d);
    F(router->timer_mode,0x42dcf4); F(router->mode,0x4257e8);
    F(router->reset,0x42591c); F(release_mode,0x42dbbc); F(release_state,0x425844);
    F(resume_token,0x4257e0); F(saved_token,0x42584c); F(other_token,0x42585c);
    F(release_timer,0x41b738); F(thread,0x42eb04);
    F(router->channel_update,0x425838); F(active,0x4257e4); F(requested,0x4257e6); F(primary,0x4013d8); F(secondary,0x4013da);
    F(zone_copy,0x425850); F(deferred_id,0x42dbba); F(state,0x42dae7); F(alert,0x41b734);
    F(monitor,0x417655); F(monitor_state,0x42259c); F(receiver,0x41b71c);
    F(secondary_flag,0x41b6fe); F(setting,0x41b72a); F(zone,0x42dae9); F(position,0x42daea);
    F(muted,0x425859); F(transition,0x41b714); F(alternate,0x41b901); F(reselect,0x41b903);
    F(channel_flag,0x41b902); F(previous,0x4013c6); F(previous_kind,0x4013c5);
    F(reply_kind,0x41b720); F(current_kind,0x425860); F(ready,0x42e1b2); F(protocol,0x4257b4);
    F(attempt_phase,0x4257ac); F(indicator,0x4227cf); F(previous_id,0x41b6c4);
    F(reply_id,0x41b724); F(current_id,0x42583c); F(other_id,0x42e1ac); F(attempts,0x4257a8);
    F(timer,0x425854); F(router->waiting,0x42dcd4); F(router->status,0x425845);
    F(router->guard,0x42e660); F(router->scan,0x42ea99); F(router->inhibit,0x4257b5);
    F(router->module,0x42dbb8); F(router->pending,0x41b6d2); F(router->ready_b,0x42e1b0);
    F(router->secondary_status,0x41b6fb); F(router->busy_ticks,0x41b6d8); F(router->special,0x41b6c9);
#undef F
    if(init) memcpy(ram+0x42e864,s->deferred,sizeof s->deferred);
    else CHECK(!memcmp(ram+0x42e864,s->deferred,sizeof s->deferred));
}

static void compare(U a,U *args)
{
    CHECK(seen<count);
    struct Effect e=logbook[seen++];
#ifndef ARM_ORACLE
    if(a!=e.target) fprintf(stderr,"expected %x actual %x\n",e.target,a);
#endif
    CHECK(a==e.target);
    if(a==0x4d260 || a==0x3eccc) {
        CHECK(args[0]>=0x510000 && args[0]<alloc_cursor && args[1]==e.b);
        if(entry==0x665 && e.b==22 && !posts[seen-1][1]) {
            for(unsigned i=0;i<22;i++) {
                unsigned untouched=i<4 || i==6 || i==7;
                if(untouched) CHECK(!posts[seen-1][i]);
                CHECK(ram[args[0]+i]==(untouched?(uint8_t)(trial^0xa5):posts[seen-1][i]));
            }
            return;
        }
#ifndef ARM_ORACLE
        for(unsigned i=0;i<e.b;i++) if(posts[seen-1][i]!=ram[args[0]+i]) {
            fprintf(stderr,"serial %u model %x stock %x\n",i,posts[seen-1][i],ram[args[0]+i]); break;
        }
#endif
        CHECK(!memcmp(posts[seen-1],ram+args[0],e.b));
    }
    if(a==0x7f7b4 || a==0x7f938) {
        CHECK(args[0]==e.a && args[1]==e.b);
        if(a==0x7f7b4) CHECK(args[2]==e.c);
    }
    if(a==0x4c620 || a==0x49710 || a==0x47230 || a==0x47244 || a==0x47258 || a==0x4726c || a==0x473b0 || a==0x474b0)
        CHECK(args[0]==e.a && args[1]==e.b);
    if(a==0x49728) CHECK(args[0]==e.a && args[1]==e.b && args[2]==e.c);
    if(a==0x482bc) CHECK(!args[0] && args[1]==e.b && args[2]==e.c);
    if(a==0x7fbb8 && (e.b==0x55238 || e.b==0x5c250)) CHECK(args[2]==e.c);
    if(a==0x7eb60 && e.b) {
        CHECK(args[0]==e.a && args[1]==e.b && args[2]==e.c);
        return;
    }
    if(a==0x7eb60) {
        CHECK(args[2]==e.c && args[1]>=0x510000 && args[1]<alloc_cursor);
#ifndef ARM_ORACLE
        for(unsigned i=0;i<(e.d?e.d:e.c);i++) if(ram[args[1]+i]!=posts[seen-1][i])
            fprintf(stderr,"post byte %u stock %x model %x\n",i,ram[args[1]+i],posts[seen-1][i]);
#endif
        CHECK(!memcmp(ram+args[1],posts[seen-1],e.d?e.d:e.c));
    }
    if(e.a || a==0x4841c || a==0x69e60 || a==0x73620) CHECK(args[0]==e.a);
    if(a==0x73620 || a==0x7f3ec || a==0x7fbb8 || a==0x49510 || a==0x49580 || a==0x49ba8) CHECK(args[1]==e.b);
#ifndef ARM_ORACLE
    if(a==0x841cc && entry==0x1144 && (args[1]!=e.b || args[2]!=e.c || args[3]!=e.d)) fprintf(stderr,"save %x %x %x vs %x %x %x\n",args[1],args[2],args[3],e.b,e.c,e.d);
#endif
    if(a==0x841cc && entry==0x11f7) {
        CHECK(args[1]==e.b && args[3]==1 && args[2]>=0x510000 && args[2]<alloc_cursor);
        CHECK(!memcmp(records.samples+e.c,ram+args[2],e.b));
        return;
    }
    if(a==0x841cc && e.a==502) CHECK(args[1]==26 && args[2]==e.c);
    else if(a==0x841cc && e.a==504) CHECK(args[1]==e.b && args[2]==e.c);
    else if(a==0x841cc) CHECK(args[1]==e.b && args[2]==e.c && args[3]==e.d);

}

#ifdef ARM_ORACLE
#define SERVICE(addr) U arm_service_##addr(U a,U b,U c,U d) { \
    U args[]={a,b,c,d}; cpu.pc=0x##addr; compare(cpu.pc,args); \
    return device_value(cpu.pc); }
SERVICE(3eccc) SERVICE(9addc) SERVICE(3effc) SERVICE(9766c) SERVICE(3ed04)
U arm_service_3f084(U a) { CHECK(a==0x4224ec); return 0; }
U arm_service_3f098(U a) { roundtrip(ram+0x4224ec,ram+a); return 0; }
SERVICE(48488) SERVICE(484a4) SERVICE(768b8) SERVICE(4e410) SERVICE(4ca18) SERVICE(4c61c) SERVICE(4b35c) SERVICE(47ac8) SERVICE(4708c) SERVICE(4ae70) SERVICE(49580) SERVICE(4970c) SERVICE(47b20) SERVICE(4a8f4) SERVICE(46f94) SERVICE(46fd4) SERVICE(47118) SERVICE(4c8a8) SERVICE(4e400)
SERVICE(4853c) SERVICE(84158) SERVICE(769d4) SERVICE(7e400) SERVICE(4d260) SERVICE(49ba8) SERVICE(4e438) SERVICE(45c00) SERVICE(4e434)
SERVICE(5f33c) SERVICE(58160) SERVICE(49350) SERVICE(5c970)
SERVICE(55ee8) SERVICE(48b14) SERVICE(48b48) SERVICE(9bf84) SERVICE(4c69c) SERVICE(98dd8) SERVICE(48578) SERVICE(5f8bc) SERVICE(5e4e8)
SERVICE(5e768) SERVICE(5e7b8) SERVICE(834a4) SERVICE(5ede8) SERVICE(58b08) SERVICE(4c620)
SERVICE(5aba4) SERVICE(48544)

SERVICE(48694) SERVICE(49710) SERVICE(47230) SERVICE(47244) SERVICE(47258) SERVICE(4726c) SERVICE(47280)
SERVICE(47318) SERVICE(473b0) SERVICE(474b0) SERVICE(4764c) SERVICE(491e8)
SERVICE(842a8) SERVICE(a03e8) SERVICE(4c658) SERVICE(402c4)
SERVICE(9e464) SERVICE(3e6a4) SERVICE(4c804) SERVICE(48678)
SERVICE(5a3c0) SERVICE(49728)
SERVICE(5abf8)
SERVICE(49660) SERVICE(83574) SERVICE(47aa4) SERVICE(4beac) SERVICE(4a300) SERVICE(483a4)
SERVICE(49510) SERVICE(4846c) SERVICE(48438) SERVICE(49828)
SERVICE(68a30) SERVICE(68b28) SERVICE(495d8) SERVICE(483fc)
SERVICE(7fa9c) SERVICE(73620) SERVICE(483f4)
 SERVICE(6bb9c) SERVICE(9e4dc) SERVICE(a1834)
SERVICE(7f7b4) SERVICE(841cc) SERVICE(4841c) SERVICE(7eb60)
SERVICE(5d5b0) SERVICE(7f3ec)
SERVICE(7fbb8)
SERVICE(65ed8)    SERVICE(46fa8) SERVICE(4ad64)
SERVICE(5ad70)  SERVICE(483cc) SERVICE(4700c) SERVICE(46fc0)  SERVICE(47cb4) SERVICE(482bc) SERVICE(48564) SERVICE(483f8)
SERVICE(4843c) SERVICE(7f938)
SERVICE(6a018) SERVICE(46fe8) SERVICE(47d80) SERVICE(46fbc) SERVICE(47af0) SERVICE(7fbe4)
SERVICE(80ed4) SERVICE(59714) SERVICE(a0a6c)
U arm_service_a09fc(U n) { return allocate_message(n); }
U arm_service_40678(void) { return 0; }
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
#endif

static void exercise(int which)
{
    int change=which==1;
    count=seen=0;
    alloc_cursor=0x510000;
    static uint8_t config[CONFIG_SIZE];
    if(!trial) { memset(config,0,CONFIG_SIZE); memcpy(ram+BASE,config,CONFIG_SIZE); }
    Codeplug b={config,CONFIG_SIZE,ram+0x4003a8,ram+0x400208};
    Router r={.service=record,.waiting=next(2),.status=next(2)?3:next(4),.guard=next(2),
        .scan=next(2),.inhibit=next(2),.module=next(5),.pending=4,.ready_b=7,
        .secondary_status=next(4),.busy_ticks=next(40),.special=next(2)};
    Session s={.router=&r,.book=&b,.active=next(3),.requested=37,.primary=1,.secondary=2,
        .state=next(3)?0:next(3),.alert=next(2),.monitor=next(2),.monitor_state=next(5),
        .receiver=next(2),.secondary_flag=8,.muted=7,.transition=9,.alternate=next(2)?1:next(7),
        .channel_flag=next(2),.previous=next(4),.previous_kind=next(3),.reply_kind=next(3),
        .current_kind=next(4),.ready=next(2),.protocol=next(4),.attempt_phase=next(3),
        .packed_link_id=0x12345678u+trial,.indicator=23,.previous_id=0x123,.reply_id=0x234,.current_id=0x345,.other_id=0x456,
        .attempts=next(2),.timer=0x234567};
    static uint8_t payload[400],output[512];
    s.frame_active=trial%3; s.carrier_notice=trial%2; s.data_default=trial%5;
    s.config_mode=trial%4; s.config_option=trial%7;
    for(unsigned i=0;i<5;i++) s.profile_words[i]=trial*53+i*271;
    for(unsigned i=0;i<2;i++) for(unsigned j=0;j<2;j++) s.band_values[i][j]=trial+i*91+j*33;
    s.prompt_override=(trial>>5)&1; s.prompt_blocked=trial%11==0;
    s.prompt_busy=trial%3; s.prompt_pending=5; s.prompt_repeat=29; r.sleep_flags=7;
    for(unsigned j=96;j<=103;j++) config[j]=ram[BASE+j]=(trial/(7+j%4))%4;
    config[130]=ram[BASE+130]=trial%5;
    config[140]=ram[BASE+140]=(trial/17)%4;
    config[110]=ram[BASE+110]=trial/80%2;
    s.prompt_timer=84; s.tone_level=32;
    s.startup_phase=trial%4;
    s.receiver_timer=81; s.alert_timer=82; s.monitor_timer=83;
    s.receiver_flag=1; s.monitor_flag=trial%2;
    s.data_message=output; s.data_capacity=sizeof output;
    s.data_payload=payload;
    s.data_address=0x540000;
    if(which>=12) {
        s.data_size=(trial/17)%400;
        s.data_mode=trial/170%4;
        if(which==13) {
            s.data_size=trial%400;
            s.data_mode=trial/400%4;
            s.current_kind=1+trial/1600%2;
            s.other_id=0xaccdefu+trial;
        }
        s.data_sequence=trial;
        s.data_options[0]=42; s.data_options[1]=23;
        s.data_tag=17; s.data_state=5;
        for(unsigned i=0;i<s.data_size;i++) payload[i]=trial+i;
        memcpy(ram+0x540000,payload,s.data_size);
    }
    s.link_slot=trial%4;
    s.editable=config; s.post=post;
    s.scanning=2;
    s.scan_flags=0x1203;
    s.power_table[0]=0x1234; s.power_table[1]=0x4321; s.power_table[2]=0x3456;
    s.retry=next(4); s.slot_state=next(3); s.resume_ready=next(2);
    s.option_enabled=next(2); s.option=next(3); s.progress=7;
    s.release_mode=1+next(2); s.release_state=next(2); s.schedule_count=9;
    r.timer_mode=next(3); r.timer[9]=next(3);
    if(which==5) {
        r.module=next(5); r.inhibit=0; r.secondary_status=0; s.alternate=6;
        s.state=0; r.special=1;
    }
    if(which>=3 && which<=4) {
        s.active=next(256);
        s.secondary=next(256);
        s.scanning=next(256);
        r.inhibit=next(5)==0;
        r.scan=next(4)==0;
        r.module=next(3)?0:next(5);
    }
    if (which==6 || which==7) {
        r.scan=which==6 ? next(2) : 0; r.module=next(5);
        r.status=3; r.guard=0; r.inhibit=0;
        if (which==7) {
            s.active=next(6); s.alternate=0; s.state=0; r.module=0;
        }
    }
    s.scan=(Scan){.list=0,.follow=next(2),.hit_state=next(3),.tx_rule=next(5),
        .hold=52,.priority_hold=290,.priority=next(2),.cursor=next(4),.count=3,
        .last=next(3),.hit=next(3),.zone=2,.phase=next(3)};
    for(unsigned i=0;i<3;i++){
        unsigned index=i==0?s.active:i==1?s.secondary:s.scanning;
        unsigned offset=BASE+CHANNEL_BASE+index*67;
        write_mem(&cpu,offset,next(9)?index+1:0,2);
        ram[offset+3]=next(36); ram[offset+7]=next(3); ram[offset+8]=next(3);
        ram[offset+25]=next(2); ram[offset+34]=next(2); ram[offset+40]=next(4); ram[offset+42]=next(2);
        ram[offset+2]=1+next(2); ram[offset+5]=next(3); ram[offset+14]=next(9);
    }
    uint8_t p[1120]={0,3,0,4,change?2:1,0,change?0x11:1,change?17:16,change?6:14};
    if(which==2) {
        p[6]=2; p[8]=0;
        r.timer_mode=next(2); r.timer[15]=next(2); r.mode=next(3);
        r.reset=next(2)?1:next(12); s.release_mode=next(3); s.release_state=next(3);
        s.resume_token=0x55; s.saved_token=next(2)*0x37; s.other_token=next(2);
        s.release_timer=0x53; s.thread=0x89;
        const unsigned ids[]={0,0,0,0x1000,0x1001,0x1111};
        s.deferred_id=ids[next(6)];
    }
    for(unsigned i=10;i<26;i++) p[i]=next(256);
    p[19]=next(3);
    if(which==3 || which==4) {
        p[4]=2; p[6]=which==3?0x12:0x1d; p[7]=17; p[8]=2;
        p[10]=next(2); p[11]=next(4);
    } else if(which==5) {
        p[18]=next(3); p[19]=next(5); p[20]=next(3);
        if(next(2)) {
            p[10]=p[11]=p[12]=0xaa; p[13]=0x0a+16*next(13);
        }
    }
    if(which==6 || which==7) {
        p[4]=2; p[6]=which==6 ? 0x1f : 0x1d; p[7]=17; p[8]=which==6 ? 0 : 2;
        p[10]=which==7 ? 1 : 0;
    }
    if(which==4 || which==6 || which==7) {
        if(which==4 && trial%5==0) p[10]=2;
        ram[BASE+94]=next(2);
        unsigned number=1+next(32);
        if(which==7) {
            unsigned offset=BASE+CHANNEL_BASE+67*s.active;
            write_mem(&cpu,offset,s.active+1,2);
            ram[offset+3]=number;
        } else number=ram[BASE+CHANNEL_BASE+67*s.active+3];
        if(which==6) number=1;
        if(number && number<=32) {
            unsigned offset=7984+(number-1)*64;
            uint8_t *row=ram+BASE+offset;
            row[5]=next(6);
            for(unsigned i=0;i<row[5];i++) {row[22+2*i]=1+next(4); row[23+2*i]=0;}
            unsigned priority=next(4);
            row[54]=priority; row[55]=priority==3 ? 255 : 0;
            row[56]=next(2); row[57]=next(5); row[58]=0;
            memcpy(config+offset,row,64);
        }
        write_mem(&cpu,BASE+10054,1,2);
        memcpy(config+10054,ram+BASE+10054,2);
        ram[BASE+7984]=next(256); ram[BASE+7985]=next(256);
        memcpy(config+7984,ram+BASE+7984,2);
        config[94]=ram[BASE+94];
        config[7986]=ram[BASE+7986]=next(2);
    }
    if(which==8) {
        p[4]=2; p[6]=0x1b; p[7]=17; p[8]=2; p[10]=next(2)?1:255; p[11]=255;
        r.scan=next(8)==0; r.inhibit=next(8)==0;
        r.module=next(3)?0:next(5);
        unsigned index=s.alternate ? s.secondary : s.active;
        unsigned offset=BASE+CHANNEL_BASE+index*67;
        write_mem(&cpu,offset+16,0x1234,4);
        write_mem(&cpu,offset+20,next(7)?0x3210:0x1234,4);
    } else if(which==9) {
        p[6]=0; p[8]=0;
        s.analog_indicator=33;
        s.alternate=next(13);
    }
    if(which>=21) {
        p[4]=2; p[5]=0; p[6]=which==21?0x18:which==22?0x3b:0x2d;
        p[7]=which==23?18:17; p[8]=2; p[9]=0;
        p[10]=which==22?trial%3:trial%80; p[11]=0;
    }
    if(which>=24 && which<=38) {
        p[4]=1; p[6]=(uint8_t[]){0xd9,0xdd,0xde,0xdf,0xe1,0xe2,0xe6,0xeb,0xed,0xe0,0xda,0xe4,0xe5,0xdb,0xdc}[which-24];
        p[7]=4; p[8]=which==31?40:2; p[10]=trial%3; p[11]=trial/3%12;
        s.silent=trial%2; s.analog_enabled=trial%5!=1; s.analog_level=14;
        s.hold=trial%11==0; s.retry_data=trial%2; s.saved_data=trial%7?0x541000:0;
        s.received_color=22; s.level=trial%44; s.lead_time=trial%3*100;
        s.audio_option=trial%2; s.tx_option=trial%2; s.deferred_data=trial%2;
        s.scan_flags=trial%2?0x100:0x103;
        s.resume_token=120; s.link_slot=trial%3;
        for(unsigned j=10;j<52;j++) if(which==31) p[j]=trial+j;
        for(unsigned j=0;j<195;j++) s.saved_indication[j]=ram[0x42e661+j]=j==6?18:j==7?16:trial+j;
        for(unsigned j=89;j<=92;j++) config[j]=ram[BASE+j]=(trial+j)%3;
    }
    if(which==33) {
        p[8]=4; p[10]=trial%15; p[11]=trial%2;
        p[12]=trial/15%4==0; p[13]=(uint8_t[]){4,5,7,9,255}[trial/60%5];
        s.sync_a=trial/6%2; s.sync_b=trial/3%2;
        s.data_saved=trial/7%3; s.policy=trial%2;
    }
    if(which>=34) {
        memset(p+10,0,17); p[8]=which==34?15:12;
        unsigned k=1+trial%3,a=which==34 || which==37?10:12;
        p[a]=trial%11?123:33; p[a+4]=45;
        if(k==3 && trial%5) { p[a]=0xf0+trial%16; p[a+1]=p[a+2]=255; }
        s.packed_link_id=0x45;
        s.slot_policy=trial/3%3; s.group_count=trial%5?1:0; s.group_ids[0]=0x123;
        p[20]=trial%4;
        if(which==34) {
            p[18]=trial%2; p[19]=1+trial/9%3; p[20]=k; p[21]=trial/7%2;
            p[22]=trial%4; p[23]=trial%2; p[24]=trial%16;
        }
    }
    if(which==37) {
        p[18]=trial%14; p[19]=trial/14%2; p[22]=trial%4;
        config[88]=ram[BASE+88]=trial/28%2;
    }
    if(which==38) {
        unsigned len=42+trial%170;
        p[8]=len+20; p[10]=trial%2; p[11]=trial%3;
        memset(p+12,0,8); p[12]=123; p[16]=45;
        p[20]=(uint8_t[]){2,3,9,0}[trial/3%4]; p[21]=1+trial%3; p[25]=trial%2;
        p[28]=len; p[29]=0;
        for(unsigned j=0;j<len;j++) p[30+j]=trial+j+1;
        if(p[20]==2) {
            p[32]=0; p[33]=len-4; p[60]=trial%31?160:191;
            if(trial%2 && len>42) memcpy(p+64,"\r\0\n\0",4);
        } else if(trial%2) p[30]=p[31]=0;
        if(len>50) memset(p+30+len-7,0,3);
        s.ack_tag=trial; s.received_sequence=trial%7?p[62]&127:0;
        s.deferred_id=trial%19?0:0x1111;
    }
    if(which>=39 && which<=44) {
        unsigned op=(unsigned[]){0x1004,0x1005,0x1006,0x1007,0x132a,0x1008}[which-39];
        p[4]=1; p[6]=op; p[7]=op>>8; p[8]=which==39?15:which==40?180:6;
        memset(p+10,0,182); p[10]=trial%11?0x45:0x23; p[11]=trial%11?0:1;
        if(which==39) {
            p[14]=33; p[18]=1+trial%3; p[20]=trial/3%3; p[21]=trial/9%4;
            p[22]=trial%2; p[23]=trial%4; p[24]=trial/2%3;
        } else if(which==40) {
            p[14]=1+trial%3; p[15]=3; p[17]=1+trial%160;
            if(p[14]==3) memset(p+10,170,4);
            for(unsigned i=0;i<p[17];i++) p[28+i]=i+3;
        } else if(which==44) { p[10]=trial%3; p[11]=trial%15; }
        else p[14]=which==41?7:which==43?13:(uint8_t[]){4,5,6,11}[trial%4];
    }
    if(which>=45 && which<=53) {
        unsigned code=(unsigned[]){0x4e3,0x5fb,0x5fd,0x5fe,0x623,0x65f,0x6b0,0x625,0x661}[which-45];
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=8;
        p[10]=trial%7?1:255; p[11]=trial%8;
        for(unsigned i=30;i<34;i++) config[i]=ram[BASE+i]=trial+i;
    }
    if(which>=54 && which<=63) {
        unsigned code=(unsigned[]){0x520,0x522,0x550,0x551,0x12bd,200,201,203,215,210}[which-54];
        p[4]=1; p[6]=code; p[7]=code>>8; p[8]=4;
        p[10]=trial%2; p[11]=trial/2%2; p[12]=trial/4%2; p[13]=trial/8%2;
        if(code<222) r.timer[code-200]=trial%7?1:2;
    }
    if(which>=64 && which<=83) {
        unsigned code=(unsigned[]){0x1289,0x12c8,0x12d2,0x12d8,0x12da,0x12de,0x12e4,0x12f3,
            0x131c,0x1323,0x136b,0x1328,0x133c,0x1341,0x134e,0x1353,0x1363,0x1367,0x1369,0x136d}[which-64];
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=4;
        unsigned a=(unsigned[]){0,1,2,3,4,5,15,16,30,31,255,256,65535,0x123,0x6415,0x6416}[trial%16];
        unsigned b=(unsigned[]){0,1,2,3,31,65535,0x1677,0x100}[trial/16%8];
        p[10]=a; p[11]=a>>8; p[12]=b; p[13]=b>>8;
    }
    if(which>=84 && which<=98) {
        unsigned code=(unsigned[]){0x125c,0x125e,0x1264,0x1266,0x126a,0x1276,0x12b3,0x12d6,
            0x12b5,0x1262,0x1268,0x128b,0x128d,0x12a8,0x12b7}[which-84];
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=which<=91?0:4;
        p[10]=trial%6; p[11]=trial/6%5; p[12]=trial/30%5;
        if(code==0x12b5 && trial%3==2) p[12]=255;
        if(code==0x12a8) p[11]=0;
        if(code==0x1268) {
            p[10]=(unsigned[]){0,1,51,52,104,105}[trial%6];
            p[11]=(unsigned[]){0,1,51,52,104,105}[trial/6%6];
        }
    }
    if(which>=99 && which<=111) {
        unsigned code=(unsigned[]){0x126c,0x126e,0x12ec,0x1334,0x133b,0x133f,0x1340,
            0x1270,0x12c0,0x12ea,0x12e6,0x12e8,0x135c}[which-99];
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=6;
        p[10]=trial%48; p[11]=trial/2%68; p[12]=trial/9%3; p[13]=trial/3%64;
        if(code==0x12ea) { p[10]=trial%3; p[11]=trial/3%6; }
        if(code==0x133f) {
            p[10]=trial%3; p[11]=trial%132; p[12]=trial/2%68;
            p[13]=trial/3%2; p[14]=trial/4%130; p[15]=trial/5%67;
        }
        if(code==0x135c && trial%2) p[10]=255;
    }

    if(which>=112 && which<=118) {
        s.records=&records;
        unsigned k=which-112;
        unsigned code=(unsigned[]){0x12fa,0x12ff,0x1304,0x1307,0x130a,0x1335,0x1338}[k];
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=(unsigned[]){3,3,4,7,5,12,23}[k];
        for(unsigned j=10;j<10u+p[8];j++) p[j]=trial*(j+7);
        p[10]=trial%2; p[11]=trial/2%2+1;
        if(code==0x1304 || code==0x130a) p[12]=trial/4%5;
        if(code==0x1338) p[12]=trial/4%15;
        if(code==0x130a) p[13]=trial/20%4;
        if(code==0x1307) { p[11]--; p[14]=trial/4%3; }
        if(trial%37==0) p[8]--;
        if(trial%41==2) p[11]=0;
        if(trial%43==3) p[10]=2;
        for(unsigned j=0;j<2;j++) {
            for(unsigned i=0;i<1112;i++) records.bank[j][i]=trial+i*13+j*51;
            records.signed_level[j]=trial*(j+31);
            records.live_word[j]=trial*(j+7);
        }
    }
    if(which>=119 && which<=125) {
        s.records=&records;
        unsigned k=which-119;
        unsigned code=(unsigned[]){0x12f5,0x12f7,0x12fd,0x1302,0x1310,0x1319,0x1317}[k];
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=(unsigned[]){1,27,4,4,7,4,0}[k];
        p[10]=trial%2; p[11]=trial/2%2+1;
        p[12]=trial/4%4; p[13]=trial/16%4;
        if(code==0x12f7) {
            p[12]=trial%11==1?2:3;
            for(unsigned j=0;j<6;j++) {
                uint32_t hz=(p[11]==1?410000000u:145000000u)+j*100000;
                if(j==5 && trial%7==0) hz=123;
                for(unsigned x=0;x<4;x++) p[13+j*4+x]=hz>>(24-8*x);
            }
        }
        for(unsigned j=0;j<2;j++) {
            for(unsigned i=0;i<1112;i++) records.bank[j][i]=trial+i*13+j*51;
            records.bank[j][18]=trial/2%14;
        }
        records.active_a=records.active_b=trial%3==1;
    }
    if(which>=126 && which<=136) {
        s.records=&records;
        unsigned k=which-126;
        unsigned code=(unsigned[]){0x130d,0x1312,0x1314,0x1361,0x12cc,0x12e0,0x12e2,
            0x131f,0x1321,0x1332,0x1349}[k];
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=(unsigned[]){15,0,7,0,0,2,4,2,9,1,3}[k];
        p[10]=trial%20; p[11]=trial/2%2+1; p[12]=trial/5%14; p[13]=trial/11%2?9:1;
        p[14]=trial/17%2?3:1; p[15]=trial; p[16]=trial/3;
        if(code==0x130d || code==0x1314) p[10]=trial%2;
        if(code==0x1349 && trial%3) p[10]=125;
        if(code==0x1332 && trial%3==2) p[10]=255;
        if(code==0x130d) {
            p[12]=3+trial/3%18; p[8]=3+4*p[12];
            for(unsigned j=0;j<p[12];j++) {
                uint32_t hz=(p[11]==1?410000000u:145000000u)+j*100000;
                if(j==2 && trial%7==0) hz=123;
                for(unsigned x=0;x<4;x++) p[13+j*4+x]=hz>>(24-8*x);
            }
        }
        for(unsigned j=0;j<2;j++) records.bank[j][1112]=code==0x1314?13:trial/5%21;
        records.queue=post_queue;
    }
    if(which>=137 && which<=144) {
        unsigned k=which-137;
        unsigned code=(unsigned[]){0x127d,0x12a6,0x12ca,0x12d0,0x12ce,0x12a2,0x1260,0x1365}[k];
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=(unsigned[]){2,1,1,0,0,0,8,1}[k];
        p[10]=trial%6;
        if(code==0x12ca) {
            p[10]=trial%34; p[8]=1+4*p[10];
            for(unsigned i=0;i<p[10];i++) {
                p[11+4*i]=i%3==1?34:0;
                p[14+4*i]=i;
            }
        }
        if(code==0x1260) {
            unsigned hz=(unsigned[]){16000000,145000000,180000000,433000000,580000000,
                560000001,740000000,760000000,1300000000,1300000001}[trial%10];
            for(unsigned j=0;j<4;j++) {
                p[10+j]=hz>>(8*j); p[14+j]=(trial%3?hz:145000000)>>(8*j);
            }
        }
    }
    static uint8_t rows[1984];
    if(which>=145 && which<=152) {
        unsigned k=which-145;
        unsigned code=(unsigned[]){0x1343,0x1345,0x134b,0x12b9,0x12c2,0x135a,0x12d4,0x12f1}[k];
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=(unsigned[]){22,20,34,2,24,0,2,2}[k];
        for(unsigned i=0;i<p[8];i++) p[10+i]=trial+i;
        if(code==0x1343) {
            p[10]=trial%3; p[11]=trial/3%12;
            for(unsigned j=0;j<10;j++) { p[12+2*j]=j==1?255:trial%16; p[13+2*j]=trial/7+20; }
        }
        if(code==0x1345) {
            s.text_table=rows;
            p[10]=trial%3; p[11]=trial/3%34; p[12]=trial%17;
            for(unsigned j=0;j<32;j++) { rows[j*62]=j%3; rows[j*62+1]=trial%17; }
        }
        if(code==0x134b) { p[10]=trial%2+1; p[11]=trial%8; }
        if(code==0x12b9) { p[10]=trial%8==7?255:trial%5; p[11]=trial/5%7==6?255:trial/5%7; }
        if(code==0x12c2) { p[10]=2; p[11]=1; p[17]=4; }
        if(code==0x12d4) { p[10]=trial%4; p[11]=0; }
        if(code==0x12f1) { p[10]=trial%401; p[11]=(trial%401)>>8; }
        s.board_id=trial;
    }
    if(which>=153 && which<=159) {
        unsigned k=which-153;
        unsigned code=(unsigned[]){0x1274,0x127b,0x12dc,0x12ef,0x1325,0x1358,0x1272}[k];
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=(unsigned[]){2,1,2,4,2,7,20}[k];
        for(unsigned i=0;i<p[8];i++) p[10+i]=trial+i;
        p[10]=trial%4;
        if(code==0x127b) p[10]=trial;
        if(code==0x12dc) p[10]=trial%4==3?255:trial%4;
        if(code==0x12ef) { p[12]=trial%11; p[13]=0; }
        if(code==0x1325) { p[10]=trial%13; p[11]=0; }
        if(code==0x1272) p[11]=trial%6;
        s.sleep_offset=trial%9;
    }
    if(which>=160 && which<=163) {
        unsigned k=which-160;
        unsigned code=(unsigned[]){0x12a4,0x12bb,0x12c4,0x12c6}[k];
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=(unsigned[]){1,1,21,17}[k];
        for(unsigned i=0;i<p[8];i++) p[10+i]=trial+i;
        p[10]=trial%4;
        if(k>=2) {
            p[11]=trial%5; p[22]=trial/3%5;
            unsigned at=k==2?14:13;
            unsigned tx=trial%11?434200000:0,rx=trial%13?tx:145000000;
            for(unsigned i=0;i<4;i++) {
                p[at+i]=tx>>(24-i*8); p[at+4+i]=rx>>(24-i*8);
            }
        }
    }
    if(which==164 || which==165) {
        p[4]=2; p[6]=which==164?0x8f:0x91; p[7]=18; p[8]=20;
        for(unsigned i=0;i<20;i++) p[10+i]=trial+i;
        p[10]=0; p[11]=trial%5; p[14]=trial/5%5;
        unsigned at=which==164?17:16;
        unsigned tx=trial%11?434200000:0,rx=trial%13?tx:145000000;
        memcpy(p+at,&tx,4); memcpy(p+at+4,&rx,4);
    }
    if(which>=166 && which<=169) {
        unsigned code=(unsigned[]){0x1355,0x1351,0x12aa,0x12ac}[which-166];
        p[4]=2; p[6]=code; p[7]=code>>8; p[9]=0;
        memset(p+10,0,72);
        if(which==166) {
            p[10]=trial%3!=0; p[11]=1+trial/3%12;
            p[8]=2;
            if(p[10]) {
                p[12]=trial/4%17; p[8]=3+4*p[12];
                for(unsigned i=0;i<p[12];i++) p[16+4*i]=trial%11?1+i:0;
            }
        } else if(which==167) {
            p[10]=trial%2+1;
            p[8]=p[10]==1?22+trial%33:18;
            for(unsigned i=1;i<p[8];i++) p[10+i]=trial+i;
            p[12]=trial/2%5;
            unsigned at=p[10]==1?15:14;
            unsigned tx=trial%11?434200000:0,rx=trial%13?tx:145000000;
            for(unsigned i=0;i<4;i++) {
                p[at+i]=tx>>(24-i*8); p[at+4+i]=rx>>(24-i*8);
            }
            if(p[10]==1) { p[23]=trial/3%3+1; p[31]=trial/9%2; }
        } else {
            unsigned op=trial%5+1;
            p[10]=op; p[12]=trial/5%6+1;
            if(which==168) {
                p[8]=(unsigned[]){0,2,4,24,4,26}[op];
                if(op==3 || op==5) {
                    unsigned off=op==3?14:16;
                    p[off-2]=1+trial/9%3;
                    p[off]=trial%251+1; p[off+2]=36;
                    for(unsigned j=0;j<16;j++) p[off+4+j]=trial+j;
                }
            } else {
                p[8]=op<=2?2:4;
                if(op==3 || op==5) {
                    unsigned off=op==3?14:16;
                    p[off-2]=trial/9%17;
                    p[8]=off-10+2*p[off-2];
                    for(unsigned j=0;j<p[off-2];j++) p[off+2*j]=1+j;
                }
            }
        }
    }
    if(which>=170 && which<=188) {
        unsigned k=which-170;
        unsigned code=(unsigned[]){0x69a,0xe10,0xe12,0xe18,0xe19,0x100a,0x100b,0x1117,
            0x111e,0x1125,0x1131,0x1135,0x1282,0x1294,0x1295,0x1296,0x12b1,0x1132,0x1133}[k];
        p[4]=2; p[6]=code; p[7]=code>>8; p[9]=0;
        p[8]=code==0x1282?162:code==0x1132?4:40;
        for(unsigned j=0;j<p[8];j++) p[10+j]=trial+j;
        p[10]=trial%3; p[11]=trial/3%2;
        if(code==0x1132 || code==0x1133) { p[10]=trial%7; p[11]=trial/7%5; }
        if(code==0xe18) { p[10]=trial%35; p[11]=0; }
        if(code==0x1282) p[10]=trial%5;
        if(code==0x100b) { p[12]=p[13]=p[14]=p[15]=0; }
    }
    if(which>=189 && which<=197) {
        unsigned code=(unsigned[]){0x1146,0x1147,0x11d1,0x122e,0x1230,0x1232,0x1234,0x1236,0x1238}[which-189];
        p[4]=2; p[6]=code; p[7]=code>>8; p[9]=0; p[8]=86;
        for(unsigned j=0;j<p[8];j++) p[10+j]=trial+j;
        p[10]=code==0x1238?trial%21:trial%13+1; p[11]=0;
    }
    if(which>=198 && which<=203) {
        unsigned code=(unsigned[]){0x11c8,0x11ca,0x1220,0x122a,0x1144,0x1145}[which-198];
        unsigned bytes=which==199 || which==201?1108:4;
        if(which>=202 && which<=203) {
            unsigned table=trial%14+1;
            static const uint8_t pages[]={0,1,1,1,10,40,8,1,1,16,1,16,1,8,1};
            uint8_t *h=p+(which==202?10:14);
            h[0]=2; h[2]=table; h[4]=trial/14%2?pages[table]:1; h[6]=2;
            bytes=12;
            if(which==202) for(unsigned i=0;i<4;i++) p[18+i]=trial+i;
        } else for(unsigned i=0;i<bytes;i++) p[10+i]=trial+(i+4)*11;
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=bytes; p[9]=bytes>>8;
        if(which<202 && trial%5==2) p[10]++;
        unsigned crc=65535;
        for(unsigned j=0;j<10+bytes;j++) {
            crc^=p[j];
            for(unsigned bit=0;bit<8;bit++) crc=crc&1?(crc>>1)^0x8408:crc>>1;
        }
        p[10+bytes]=crc^(trial%7==1); p[11+bytes]=crc>>8;
    }
    if(which>=204 && which<=218) {
        unsigned code=(unsigned[]){0x11fa,0x11fb,0x11fe,0x11ff,0x11fc,0x11fd,0x1203,0x120c,
            0x120d,0x120e,0x120f,0x1200,0x1201,0x1136,0x1137}[which-204];
        p[4]=2; p[6]=code; p[7]=code>>8; p[8]=20; p[9]=0;
        for(unsigned j=0;j<20;j++) p[10+j]=trial+j;
        p[16]=trial%4; p[17]=0; p[18]=trial/4%4; p[19]=0; p[24]=trial%3; p[25]=0;
    }
    if(which>=219 && which<=224) {
        unsigned code=(unsigned[]){0x665,0x11c6,0x11cf,0x1141,0x1158,0x11f7}[which-219];
        p[4]=2; p[6]=code; p[7]=code>>8; p[9]=0;
        p[8]=code==0x665?10:code==0x11c6?4:6;
        if(code==0x11f7) {
            unsigned size=trial%64,rate=trial%3?8000:16000;
            p[8]=48+size;
            p[10]=1+trial%54; p[11]=0; p[12]=size+44; p[13]=0;
            p[42]=rate; p[43]=rate>>8; p[44]=p[45]=0;
            for(unsigned i=0;i<size;i++) p[58+i]=i+trial;
        } else {
            if(code==0x11c6 || code==0x665) {
                for(unsigned i=0;i<p[8];i++) p[10+i]=trial+(i+4)*11+(trial%3)*17;
            } else {
                p[10]=p[12]=code==0x11cf?0x21:0x20;
                p[11]=p[13]=code==0x11cf?2:18;
                p[14]=trial%4; p[15]=0;
            }
            unsigned crc=65535;
            for(unsigned j=0;j<10u+p[8];j++) {
                crc^=p[j];
                for(unsigned bit=0;bit<8;bit++) crc=crc&1?(crc>>1)^0x8408:crc>>1;
            }
            p[10+p[8]]=crc^(trial%7==1); p[11+p[8]]=crc>>8;
        }
    }
    if(which>=225 && which<=230) {
        unsigned code=(unsigned[]){0xe11,0x129a,0x129c,0x12a1,0x11cc,0x1140}[which-225];
        p[4]=2; p[6]=code; p[7]=code>>8; p[9]=0; p[8]=code==0x1140?22:4;
        p[10]=trial%3; p[11]=0;
        if(code==0x11cc) { p[10]=70; p[11]=32; p[12]=trial%5; p[13]=0; }
        if(code==0x1140) {
            unsigned crc=65535;
            for(unsigned j=0;j<32;j++) {
                crc^=p[j];
                for(unsigned bit=0;bit<8;bit++) crc=crc&1?(crc>>1)^0x8408:crc>>1;
            }
            p[32]=crc^(trial%2); p[33]=crc>>8;
        }
    }
    if(which>=231 && which<=243) {
        unsigned code=(unsigned[]){0xca,0xcf,0x1003,0x1126,0xcc,0xd0,0xd1,0xd4,
            0xdc,0xdd,0xde,0x113c,0x1286}[which-231];
        p[4]=which<235?1:2; p[6]=code; p[7]=code>>8; p[8]=2; p[9]=0;
    }
    if(which>=244) {
        p[4]=2; p[6]=which==244?0xd4:0xd0; p[7]=0; p[8]=2; p[9]=0;
    }
    if(which>=246) {
        unsigned k=which-246;
        unsigned code=(unsigned[]){0x1176,0x1178,0x202a,0x202c,0x202e,0x2030,0x2032,
            0x2034,0x2036,0x2038,0x203a,0x203c,0x2af8,0x2afa,0x2afd}[k];
        unsigned end=(unsigned[]){10,14,22,12,20,10,12,10,10,42,10,22,10,68,14}[k];
        p[4]=k<12?3:10; p[5]=0; p[6]=code; p[7]=code>>8; p[8]=end-10; p[9]=0;
        for(unsigned i=10;i<end;i++) p[i]=next(256);
        if(code==0x2afd) { p[12]=0xf9+2*(trial%3); p[13]=0x2a; }
        unsigned crc=65535;
        for(unsigned j=0;j<end;j++) {
            crc^=p[j];
            for(unsigned bit=0;bit<8;bit++) crc=crc&1?(crc>>1)^0x8408:crc>>1;
        }
        p[end]=crc^(trial%5==1); p[end+1]=crc>>8;
    }
    memcpy(ram+PACKET,p,sizeof p);
    write_mem(&cpu,BASE+82,next(2)?read_mem(&cpu,PACKET+10,4):0x234,4);
    if(which>=34) write_mem(&cpu,BASE+82,0x123,4);
    memcpy(config+82,ram+BASE+82,4);
    const unsigned indices[]={s.active,s.secondary,s.scanning,s.primary};
    for(unsigned i=0;i<4;i++) {
        unsigned offset=CHANNEL_BASE+indices[i]*67;
        memcpy(config+offset,ram+BASE+offset,67);
    }
    r.channel_update=9;
    r.session=&s;
    r.message=p;
    r.available=p[8]+12+(which>=198?256*p[9]:0);
    if(which>=12) {
        r.reset=trial%17;
        r.selector=trial/17%10;
        if(which==13) {
            r.reset=3;
            r.selector=trial/3200;
        }
        s.progress=trial/170%3;
        s.link_phase=trial/510%3;
        s.release_mode=trial/1530%3;
        s.stored_channel=123;
        config[137]=ram[BASE+137]=next(2);
    } else if(which>=10) {
        r.timer[which-5]=trial%4 ? 1 : 2;
        s.scan.priority_id=1+next(3);
        s.scan.priority_count=1;
        for(unsigned i=0;i<3;i++) s.scan.ids[i]=i+1;
        s.scan.remaining=150;
        s.thread=0x77;
    }
    if(which>=17) {
        s.monitor=1; s.prompt_blocked=0; s.monitor_flag=0;
        s.prompt_busy=trial/160%2; s.prompt_pending=trial/320%11;
        s.prompt_queue[0]=trial%80;
        s.monitor_state=trial/5%5;
        s.part_count=3; s.part_index=trial%3;
        s.prompt_repeat=trial%17==0 ? 65535 : trial%5;
        s.tone_started=trial%2;
        for(unsigned i=0;i<3;i++) s.parts[i]=(PromptPart){i*300,50+i*10};
        config[96]=ram[BASE+96]=config[100]=ram[BASE+100]=1;
    }
    if(which>=24) {
        s.scan.priority_count=s.scan.priority; s.scan.priority_id=1;
        s.scan.cursor=1+trial%3;
        for(unsigned i=0;i<3;i++) s.scan.ids[i]=i+1;
        s.progress=trial/17%2; s.muted=trial/34%2; s.release_mode=trial/68%3;
        r.timer[1]=trial%3; r.timer[3]=trial%2;
    }
    if(which==33) { r.reset=p[10]; r.selector=trial%2; s.link_flag=1; }
    if(which>=34) {
        s.monitor=trial/5%2; s.scan_flags=trial/9%2?0x100+trial%2:0;
        s.receiver=trial%11!=0; s.digital_level=12;
        s.analog_enabled=trial%13!=2;
        if(which==35) r.inhibit=1;
    }
    if(which==37) {
        r.reset=trial%3?0:p[18]; s.state=trial%7==1?2:0;
        r.module=trial/9%4;
    }
    if(which>=39) {
        r.scan=trial%17==3; r.inhibit=trial%13==3; r.module=trial%2?0:2;
        r.guard=trial%5==1; r.status=trial%7?3:1;
        s.alternate=trial/4%4; s.active=0;
        for(unsigned i=0;i<3;i++) {
            unsigned base=CHANNEL_BASE+67*i;
            config[base]=i+1; config[base+1]=0;
            config[base+2]=trial%7==1?2:1; config[base+14]=which==40?trial%4:0;
            memcpy(ram+BASE+base,config+base,67);
        }
        s.data_options[0]=7; s.data_options[1]=8; s.data_mode=1+trial%3;
    }
    if(which>=45 && which<=53) {
        r.ready_a=trial%24; r.ready_b=trial%8;
        s.channel_mode=2; s.level=trial%32; s.flag_d3=1;
        r.channel_update=trial/13%8;
        r.status=trial/8%12; r.pending=trial%2;
        s.setting=trial%4; s.position=trial%20; s.zone_copy=11;
        s.requested=trial%3; s.alternate=trial%13;
        s.scan.prior_state=trial%5;
        if(which==45) { r.status=trial/5%4; s.alternate=0; }
        if(which==47 && trial%2) {
            r.ready_b=3;
            s.alternate=trial%13;
            if(trial%5==1) { s.deferred_id=0x1007; s.deferred[10]=0x45; s.deferred[14]=4; }
        }
    }
    if(which>=54 && which<=63) {
        if(which==63) { s.resume_token=trial*13371; s.lead_time=trial%2?76543:12345678; }
        s.primary=1;
        config[CHANNEL_BASE+67+38]=trial%6?1:0;
        config[CONTACT_BASE]=trial%5!=1;
        config[CONTACT_BASE+1]=trial%3;
        memcpy(ram+BASE+CONTACT_BASE,config+CONTACT_BASE,22);
        memcpy(ram+BASE+CHANNEL_BASE+67,config+CHANNEL_BASE+67,67);
        s.silent=trial%11==2;
        s.link_slot=1+trial/16%2; s.muted=which==54?4:trial/7%5;
        s.policy=trial/32%3; s.slot_seen[1]=trial/96%2; s.slot_seen[2]=trial/192%2;
        s.ready=trial/3%2; s.slot_state=trial/5%2;
        r.module=trial/11%5; r.timer_mode=trial/13%2;
        s.schedule_count=trial/5%4;
        r.ccl_thread=0x77;
        write_mem(&cpu,0x42eb08,0x77,4); write_mem(&cpu,0x42eb10,0x77,4);
    }
    if(which>=64) {
        r.module=trial/128%6; r.inhibit=trial%13==2; r.scan=trial%11==4;
        memcpy(ram+BASE+50,config+50,100);
        s.option_flags=trial*31;
    }
    if(which>=84) {
        r.module=trial%17==1?3:trial/117%2*2;
        r.ready_a=trial%32;
        unsigned ix=s.alternate?s.secondary:s.active;
        unsigned start=CHANNEL_BASE+ix*67;
        uint8_t *q=config+start;
        q[0]=trial%31!=0; q[1]=0; q[2]=trial/36%2+1; q[7]=trial/72%3;
        q[28]=1+trial%51; q[30]=51-trial%51; q[27]=trial/216%4; q[29]=trial/108%4; q[34]=trial/3%2; q[36]=trial/6%3;
        memcpy(ram+BASE+start,q,67);
        for(unsigned j=0;j<5;j++) config[6064+j*34]=ram[BASE+6064+j*34]=j%2;
        for(unsigned j=38;j<42;j++) config[j]=ram[BASE+j]=trial+j;
    }
    if(which>=99) {
        r.module=trial/97%5;
        s.codec_mode=trial/48%5; s.codec_bank=trial/13%3;
        s.ref_select=trial/45%2; s.option135c=trial/2%2;
        s.level_ref[0][0]=trial%18; s.level_ref[0][1]=trial/5%85;
        s.level_ref[1][0]=7; s.level_ref[1][1]=trial/3%74;
        s.audio_tx=trial%3; s.audio_rx=trial/4%2;
        for(unsigned j=0;j<48;j++) config[1664+22*j]=ram[BASE+1664+22*j]=j%3;
        for(unsigned j=0;j<30;j++) config[164+50*j]=ram[BASE+164+50*j]=j%4?1:0;
    }
    if(which>=112) {
        r.module=trial%13==1?4:trial/7%2*2;
        r.secondary_status=trial/8%3; s.alternate=trial%13==5;
        r.status=trial/37%4;
    }
    if(which>=119) {
        r.secondary_status=trial%11?2:0; r.ready_a=trial%7?23:21;
        s.alternate=trial/4%4; r.module=trial%17==3?3:trial/7%2*2;
    }
    if(which>=126) {
        s.secondary_flag=trial%2;
        s.alternate=trial%7==2;
        r.secondary_status=trial/4%3;
    }
    if(which>=137) {
        s.sample_status=trial;
        for(unsigned i=0;i<7;i++) {
            s.samples[0][i]=trial+41*i; s.samples[1][i]=trial*2+17*i;
        }
        s.zone=0;
        for(unsigned j=0;j<16;j++) {
            config[10054+j*2]=j<trial%17?j%3+1:0; config[10055+j*2]=0;
        }
        memcpy(ram+BASE+10054,config+10054,32);
        memcpy(ram+BASE+CHANNEL_BASE-16,config+CHANNEL_BASE-16,32*67);
        memcpy(ram+BASE+6064,config+6064,34*256);
        s.group_count=trial%33;
        for(unsigned j=0;j<32;j++) s.group_ids[j]=trial*17+j;
        r.module=trial/53%5; s.codec_mode=trial/10%5; s.scanning=1;
    }
    if(which>=145) {
        r.module=trial%17==2?3:0;
        if(which==147) { r.module=trial%7?3:2; r.reset=trial%5?1:0; }
        memcpy(ram+BASE,config,CONFIG_SIZE);
    }
    if(which>=153 && which<=159) {
        r.module=trial/5%5; s.alternate=trial/25%4;
        s.current_kind=trial/11%4;
        s.ref_select=s.second_reference=1;
        unsigned ix=selected_channel(r.scan,s.alternate,s.active,s.secondary,s.scanning);
        uint8_t *q=config+CHANNEL_BASE+67*ix;
        q[0]=trial%23!=1; q[2]=trial/100%2+1;
        q[27]=q[29]=0; q[25]=trial%2;
        s.codec[94]=trial/4;
        memcpy(ram+BASE,config,CONFIG_SIZE);
    }
    if(which>=160) {
        r.module=trial/7%5; s.alternate=trial/5%3;
        for(unsigned i=0;i<3;i++) {
            unsigned base=CHANNEL_BASE+67*i;
            config[base]=i+1; config[base+1]=0; config[base+2]=1+trial/3%2;
            config[10054+2*i]=i+1; config[10055+2*i]=0;
        }
        memcpy(ram+BASE,config,CONFIG_SIZE);
    }
    if(which==164 || which==165) {
        r.status=3; r.guard=0; r.scan=0;
        memset(config+10060,0,26);
        for(unsigned i=3;i<32;i++) memset(config+CHANNEL_BASE+67*i,0,2);
        memcpy(ram+BASE,config,CONFIG_SIZE);
    }
    if(which>=166) {
        r.module=trial/10%5; s.zone=0;
        memset(config+1664,0,4400+1088);
        for(unsigned i=0;i<5;i++) {
            uint8_t *c=config+1664+i*22;
            c[0]=i==1 && trial%2?0:i+1; c[1]=i%2+1;
            c[18]=trial+i; c[19]=13; c[20]=47;
        }
        for(unsigned i=0;i<4;i++) {
            uint8_t *g=config+6064+i*34;
            g[0]=i+1; g[1]=3; g[18]=1; g[19]=2; g[20]=4;
        }
        for(unsigned i=0;i<3;i++) {
            uint8_t *q=config+CHANNEL_BASE+i*67;
            q[37]=q[38]=i+1; q[47]=trial/7%4; q[48]=0;
        }
        memset(config+CHANNEL_BASE+3*67,0,2);
        memcpy(ram+BASE,config,CONFIG_SIZE);
    }
    if(which>=170) {
        s.phase_index=trial%2; s.phases[0]=trial/2%6; s.phases[1]=trial/3%6;
        s.phase_mode=trial/10%6; s.level=trial/3%32; s.startup_phase=trial%4;
        s.sample_pending=1; r.mode=trial/3%3; r.timer[20]=trial/7%2; r.call_phase=trial/13%2;
        for(unsigned j=0;j<4;j++) s.level_limit[j]=45*j+32;
        for(unsigned j=0;j<9;j++) s.aux_data[j]=trial+j;
        write_mem(&cpu,0x42eb20,0x77,4);
        if(which==174) {
            s.records=&records;
            records.bank[0][2]=trial; records.bank[0][3]=trial/7%8;
        }
        if(which==176 || which>=187) for(unsigned i=0;i<3;i++) {
            unsigned base=CHANNEL_BASE+67*i;
            config[base+27]=config[base+29]=trial%3?0:1;
            config[base+28]=config[base+30]=0;
        }
        memcpy(ram+BASE,config,CONFIG_SIZE);
    }
    if(which>=189) {
        s.records=&records; records.selected=trial%2; records.serial=serial_output;
        r.secondary_status=trial%3;
        for(unsigned i=0;i<2;i++) {
            for(unsigned j=0;j<1194;j++) records.bank[i][j]=trial+j*11+i*17;
            records.bank[i][1112]=trial%21;
            records.bank[i][1113]=0;
        }
    }
    if(which>=198) {
        static uint8_t extra[3240],text[1984];
        records.dirty=0;
        if(which>=202 && which<=203) {
            if(trial/5%2) r.module=6;
            records.extra=extra; s.text_table=text;
            for(unsigned i=0;i<3240;i++) extra[i]=trial+i;
            memcpy(ram+0x42c672,extra,sizeof extra);
            memcpy(config+CONFIG_SIZE-16,extra,16);
            for(unsigned i=0;i<1984;i++) text[i]=trial-i;
        }
    }
    if(which>=204) {
        r.secondary_status=trial/3%5;
        r.auxiliary=2;
    }
    if(which>=219) {
        static uint8_t samples[128];
        records.samples=samples; records.capacity=sizeof samples;
        records.dirty=0; records.active_b=trial/3%2;
        r.ready_a=trial%13?23:0;
        r.secondary_status=which==224?(trial%7==1?1:6):which==221?(trial%2?2:5):2+trial%3;
        if(which==219) {
            r.secondary_status=trial&255;
            records.active_b=trial>>8;
        }
        memcpy(ram+0x41b750,records.catalog,54*8);
    }
    if(which>=225) {
        r.sleep_flags=trial%7==1; r.call_phase=trial%4;
        r.mode=2; s.prompt_blocked=trial%11==3; s.silent=0;
        s.receiver=trial/9%2;
        if(which==230 && !(trial%2)) s.alternate=1;
    }
    if(which>=231) {
        r.activity=s.prompt_blocked=trial%7==4;
        config[94]=ram[BASE+94]=trial%2;
        r.inhibit=trial%11==2; r.scan=trial%13==2;
        r.status=trial/3%4; r.waiting=trial%3==0;
        for(unsigned i=0;i<23;i++) r.timer[i]=trial%3?1:2;
    }
    if(which>=244) {
        r.timer[which==244?12:8]=1;
        s.transition=trial/4%2; s.carrier=trial%2; s.above=trial/10%11;
        s.below=trial/3%4; s.sample_pending=trial/8%10;
        s.active=0; s.primary=0; s.secondary=1; s.alternate=trial/12%5;
        s.low_band=trial/7%2; s.codec_mode=trial%4; s.silent=trial/11%2;
        s.ref_select=trial/16%2; s.second_reference=trial/32%2;
        s.option147=trial/9%18; s.sample_status=trial/5%70;
        s.level_a=trial%46; s.level_b=trial%71;
        for(unsigned i=0;i<20;i++) s.live_levels[i]=(i*11+trial/4)%77;
        s.level_ref[0][0]=s.live_levels[1]; s.level_ref[0][1]=s.live_levels[11];
        for(unsigned i=0;i<6;i++) s.ref_secondary[i]=(trial+7*i)%63;
        for(unsigned i=0;i<4;i++) s.ref_extra[i]=(trial+5*i)%71;
        config[136]=trial%47==0;
        uint8_t *q=config+CHANNEL_BASE;
        q[2]=trial/5%4+1; q[24]=trial/7%4; q[25]=trial/3%10; q[29]=trial%3;
        unsigned hz=trial%3?438000000:149000000;
        memcpy(q+20,&hz,4);
        if(which==245) {
            s.above=s.monitor=r.module=r.scan=s.muted=s.prompt_blocked=0;
            r.sleep_flags=9; r.secondary_status=0; s.sleep_enabled=1; s.dual_sleep=trial%2;
            s.sleep_interval=trial%101; s.link_flag=trial/4%2;
            write_mem(&cpu,0x42eb10,0x77,4);
        }
        memcpy(ram+BASE,config,CONFIG_SIZE);
    }
    if(which>=246) {
        records.module_output=module_output; records.roundtrip=roundtrip;
        records.signed_level[0]=trial*37; records.signed_level[1]=trial*21;
        for(unsigned j=0;j<184;j++) s.codec[j]=next(256);
        for(unsigned j=0;j<96;j++) ram[0x4224ec+j]=records.module_record[j]=next(256);
        for(unsigned j=0;j<16;j++) ram[0x411c28+j+(j>=8)]=records.module_fields[j]=next(256);
        failures=trial%3;
    }
    /* Keep boot lookups inside a populated zone. */
    if(!s.state && (s.startup_phase==1 || s.startup_phase==2 || r.ready_a==23)) {
        unsigned offset=10052+50*s.zone;
        unsigned slot=offset+2*s.position;
        config[offset]=ram[BASE+offset]=1;
        config[slot]=ram[BASE+slot]=1; config[slot+1]=ram[BASE+slot+1]=0;
        config[CHANNEL_BASE]=ram[BASE+CHANNEL_BASE]=1;
        config[CHANNEL_BASE+1]=ram[BASE+CHANNEL_BASE+1]=0;
    }
    sync_state(&s,1);
    entry=which>=10 && which<21 ? 195u+which : p[6]+256u*p[7];
    unsigned outer=which==59 && trial%2 ? 0x111 : entry;
    if(which>=231 && entry<=222 && trial%2) outer=0x111;
    unsigned selector=r.selector,argument=trial%257;
    unsigned direct=0;
    if(which==17) {
        direct=0x5c37c;
        selector=1; argument=trial%80;
        uint8_t id=argument;
        prompt_speech(&s,&id,1);
    } else if(which==18) {
        direct=0x5c250;
        prompt_tick(&s);
    } else if(which==19) {
        direct=0x5bf5c; selector=trial%3==0;
        prompt_stop(&s,selector);
    } else if(which==20) {
        direct=0x55238;
        prompt_unmute(&s);
    } else if(which==14) { selector=trial%50; session_prompt(&r,selector); }
    else if(which==15) { selector=trial%32; sp_timer_start(&r,selector,argument); }
    else if(which==16) { selector=trial%32; sp_timer_stop(&r,selector); }
    else if(which>=12 && which<21) session_dispatch(&s,selector,argument);
    else route_worker(&r,SP,outer,PACKET,p[4],entry,r.available);
    failures=trial%3;
#ifdef ARM_ORACLE
    if(direct) ((void (*)(U,U))direct)(selector,argument);
    else if(which==14) ((void (*)(U))0x5c68c)(selector);
    else if(which==15) ((void (*)(U,U))0x58368)(selector,argument);
    else if(which==16) ((void (*)(U))0x58698)(selector);
    else if(which>=12 && which<21) ((void (*)(U,U))0x6bca8)(selector,argument);
    else ((void (*)(U,U,U))0x70eb8)(outer,PACKET,r.available);
    CHECK(seen==count && !memcmp(p,ram+PACKET,sizeof p));
#else
    cpu.pc=0x70eb8; cpu.r[13]=STACK; cpu.r[14]=END;
    cpu.r[0]=outer; cpu.r[1]=PACKET; cpu.r[2]=r.available;
    if(which>=12 && which<21) { cpu.pc=0x6bca8; cpu.r[0]=selector; cpu.r[1]=argument; }
    if(which>=14 && which<21) cpu.pc=direct ? direct : which==14 ? 0x5c68c : which==15 ? 0x58368 : 0x58698;
    for(U i=0;cpu.pc!=END;i++){
        U a=cpu.pc;
        CHECK(!cpu.stop && i<100000);
        if(a==0x40678) { cpu.r[0]=0; cpu.pc=cpu.r[14]; continue; }
        if(a==0xa09fc) { cpu.r[0]=allocate_message(cpu.r[0]); cpu.pc=cpu.r[14]; continue; }
        if(a==0x3f084) { CHECK(cpu.r[0]==0x4224ec); cpu.pc=cpu.r[14]; continue; }
        if(a==0x3f098) { roundtrip(ram+0x4224ec,ram+cpu.r[0]); cpu.pc=cpu.r[14]; continue; }
        if((a>=0x5b614 && a<0x5b9cc) || (a>=0x5b07c && a<0x5b100) ||
           (a>=0x54374 && a<0x54380) || (a>=0x55dac && a<0x55e44) ||
           (a>=0x5ad54 && a<0x5ad6c) || (a>=0x5bb68 && a<0x5bc4c) ||
           (a>=0x540f8 && a<0x5434c) || (a>=0x69e60 && a<0x69f0c) || (a>=0x7c22c && a<0x7c264) ||
           (a>=0x55478 && a<0x55c34) || (a>=0x5bdd8 && a<0x5bf14) || (a>=0x58000 && a<0x5809c) || (a>=0x55e4c && a<0x55ee4) ||
           (a>=0x7c110 && a<0x7c1d4) || (a>=0x7bf5c && a<0x7bfc8) ||
           (a>=0x54874 && a<0x54924) || (a>=0x5a1fc && a<0x5a3ac) ||
           (a>=0x58be4 && a<0x58c8c) || (a>=0x55278 && a<0x55300) ||
           (a>=0x5a684 && a<0x5a74c) || (a>=0x7722c && a<0x77328) || (a>=0x79574 && a<0x79ff0) ||
           (a>=0x3ed24 && a<0x3ef78) || (a>=0x3f0e0 && a<0x3f1c8) ||
           (a>=0x5d2d8 && a<0x5d4f0) || (a>=0x5a75c && a<0x5a868) ||
           (a>=0x5cd50 && a<0x5d2d8) || (a>=0x5d830 && a<0x5dbac) ||
           (a>=0x5ab34 && a<0x5aba0) || (a>=0x5b554 && a<0x5b5fc) ||
           (a>=0x5dd64 && a<0x5ddf0) || (a>=0x5d52c && a<0x5d594) ||
           (a>=0x5b290 && a<0x5b3e4) || (a>=0x78954 && a<0x78978) ||
           (a>=0x6a0c8 && a<0x6a14c) || (a>=0x5fb50 && a<0x5fc10) ||
           (a>=0x680fc && a<0x681a4) || (a>=0x78800 && a<0x78954) ||
           (a>=0x7a1a0 && a<0x7a23c) || (a>=0x79308 && a<0x79564) || (a>=0x7ab98 && a<0x7af64) ||
           (a>=0x7bdb8 && a<0x7bf20) || (a>=0x7a0a4 && a<0x7a1a0) ||
           (a>=0x76e3c && a<0x7715c) || (a>=0x78978 && a<0x79308) || (a>=0x3e548 && a<0x3e55c) ||
           (a>=0x7af64 && a<0x7bdb8) || (a>=0x7a000 && a<0x7a0a4) ||
           (a>=0x7a4ac && a<0x7ab98) || (a>=0x77170 && a<0x7722c) ||
           (a>=0x72c64 && a<0x72c90) || (a>=0x76cc4 && a<0x76e3c) || (a>=0x77338 && a<0x78800) ||
           (a>=0x404cc && a<0x40504) || (a>=0x60ab0 && a<0x60d8c) || (a>=0x5d6dc && a<0x5d7e8) ||
           (a>=0x3e55c && a<0x3e5b4) || (a>=0x5f890 && a<0x5f8b8) ||
           (a>=0x5af48 && a<0x5b04c) || (a>=0x5cc14 && a<0x5cd44) ||
           (a>=0x5b40c && a<0x5b550) || (a>=0x581d8 && a<0x58234) ||
           (a>=0x59df0 && a<0x59e74) || (a>=0x5e9f4 && a<0x5eb80) ||
           (a>=0x5a4f8 && a<0x5a518) || a==0x71264 || (a>=0x7bf38 && a<0x7bf58) ||
           (a>=0x681b8 && a<0x6836c) || (a>=0x5fa84 && a<0x5fb40) ||
           (a>=0x60e40 && a<0x60ef0) || (a>=0x5fc10 && a<0x5fcd4) ||
           (a>=0x62f74 && a<0x63938) || (a>=0x5f040 && a<0x5f1c4) ||
           (a>=0x734e0 && a<0x73610) || (a>=0x5ec80 && a<0x5ed84) ||
           (a>=0x66a78 && a<0x67dd8) || (a>=0x27ed0 && a<0x27fe8) ||
           (a>=0x627d0 && a<0x62f74) || (a>=0x5eb9c && a<0x5ec80) ||
           (a>=0x5ed84 && a<0x5ede4) || (a>=0x5eec0 && a<0x5ef20) ||
           (a>=0x66384 && a<0x66824) || (a>=0x62588 && a<0x6271c) ||
           (a>=0x7c090 && a<0x7c0f4) || (a>=0x7c1e8 && a<0x7c220) ||
           (a>=0x63938 && a<0x63c3c) || (a>=0x63e38 && a<0x64130) ||
           (a>=0x65b30 && a<0x65de8) || (a>=0x660a0 && a<0x661d0) ||
           (a>=0x57d84 && a<0x57da0) || (a>=0x580b0 && a<0x58144) ||
           (a>=0x60450 && a<0x606f0) || (a>=0x60740 && a<0x60a68) ||
           (a>=0x643cc && a<0x64550) || (a>=0x658a0 && a<0x65a1c) ||
           (a>=0x5e89c && a<0x5e9ec) || (a>=0x6141c && a<0x61538) || (a>=0x611c4 && a<0x6139c) ||
           (a>=0x68764 && a<0x688e4) || (a>=0x623dc && a<0x62570) ||
           (a>=0x65edc && a<0x66088) || (a>=0x2b328 && a<0x2b344) ||
           (a>=0x64994 && a<0x64a5c) || (a>=0x64878 && a<0x6496c) ||
           (a>=0x6210c && a<0x621d0) || (a>=0x67dd8 && a<0x680ec) || (a>=0x59038 && a<0x590c8) ||
           (a>=0x66848 && a<0x6699c) || (a>=0x61548 && a<0x61860) ||
           (a>=0x5df88 && a<0x5e150) || (a>=0x5fcec && a<0x5fe5c) ||
           (a>=0x661f4 && a<0x66268) || (a>=0x662d4 && a<0x66374) ||
           (a>=0x5ef20 && a<0x5f014) || (a>=0x5e850 && a<0x5e888) ||
           (a>=0x7d7e8 && a<0x7daa4) || (a>=0x7dc24 && a<0x7e1f4) ||
           (a>=0x64b44 && a<0x64b98) || (a>=0x6415c && a<0x641fc) ||
           (a>=0x61e5c && a<0x62074) || (a>=0x5b610 && a<0x5b614) ||
           (a>=0x60de4 && a<0x60e38) || (a>=0x62744 && a<0x627c8) ||
           (a>=0x642a4 && a<0x6431c) || (a>=0x7c274 && a<0x7c950) || (a>=0x7cb7c && a<0x7cd58) ||
           (a>=0x7cfac && a<0x7d1c4) || (a>=0x7daa4 && a<0x7dc10) ||
           (a>=0x7e1f4 && a<0x7e3f0) || (a>=0x7c950 && a<0x7cb3c) || (a>=0x7cd64 && a<0x7cf70) ||
           (a>=0x7d1d0 && a<0x7d7b0) || (a>=0x7e470 && a<0x7e994) ||
           (a>=0x64a7c && a<0x64b34) || (a>=0x64ba8 && a<0x64fcc) ||
           (a>=0x65a38 && a<0x65b1c) || (a>=0x64794 && a<0x64864) ||
           (a>=0x61138 && a<0x611b4) || (a>=0x63d40 && a<0x63db8) ||
           (a>=0x613c4 && a<0x61410) || (a>=0x5bc84 && a<0x5bdbc) ||
           (a>=0x5f26c && a<0x5f31c) || (a>=0x5de0c && a<0x5deb0) ||
           (a>=0x5ba94 && a<0x5bb50) || (a>=0x5dec4 && a<0x5df70) ||
           (a>=0x5e16c && a<0x5e4dc) || (a>=0x65e08 && a<0x65ec0) ||
           (a>=0x5f1d0 && a<0x5f254) || (a>=0x618d0 && a<0x61e50) ||
           (a>=0x669b8 && a<0x66a68) || (a>=0x621f0 && a<0x623cc) ||
           (a>=0x61b7c && a<0x61c34) || (a>=0x645a8 && a<0x64788) ||
           (a>=0x63dc8 && a<0x63e28) || (a>=0x60f04 && a<0x61128) ||
           (a>=0x62074 && a<0x620f4) || (a>=0x63c74 && a<0x63d30) ||
           (a>=0x641fc && a<0x6429c) || (a>=0x61880 && a<0x618c4) ||
           (a>=0x6432c && a<0x643ac) || (a>=0x66268 && a<0x662bc) ||
           (a>=0x55074 && a<0x5520c) || (a>=0x5a91c && a<0x5a9ac) ||
           (a>=0x5b9e4 && a<0x5ba80) || (a>=0x6ec0c && a<0x6ecbc) ||
           (a>=0x6c2a4 && a<0x6c508) || (a>=0x5a870 && a<0x5a91c) || (a>=0x5a9ac && a<0x5aaf4) ||
           (a>=0x55c54 && a<0x55d94) || (a>=0x5dbf8 && a<0x5dd30) ||
           (a>=0x7bfd4 && a<0x7c080) || (a>=0x69d24 && a<0x69e4c) ||
           (a>=0x57fa0 && a<0x58000) || (a>=0x6899c && a<0x68a1c) ||
           (a>=0x6c174 && a<0x6c184) || (a>=0x6837c && a<0x68398) ||
           (a>=0x6e714 && a<0x6e81c) || (a>=0x64fe0 && a<0x65884) || (a>=0x5a124 && a<0x5a1a0) ||
           (a>=0x5a4dc && a<0x5a4f8) || (a>=0x5d7e8 && a<0x5d824) ||
           (a>=0x5a5b8 && a<0x5a674) || (a>=0x5bf30 && a<0x5bf54) ||
           (a>=0x581ac && a<0x581d4) || (a>=0x58e94 && a<0x58fe4) ||
           (a>=0x711e8 && a<0x71254) || (a>=0x6ecbc && a<0x6ef30) ||
           (a>=0x54a80 && a<0x54fe4) || (a>=0x6d010 && a<0x6d5b8) ||
           (a>=0x69ff0 && a<0x6a010) || (a>=0x59fc0 && a<0x5a0f8) ||
           (a>=0x6b2f8 && a<0x6ba98) || (a>=0x597ec && a<0x5990c) ||
           (a>=0x6d99c && a<0x6de88) || (a>=0x69f20 && a<0x69fdc) ||
           (a>=0x54394 && a<0x545f4) || (a>=0x5493c && a<0x54a68) ||
           (a>=0x547e0 && a<0x54874) || (a>=0x68658 && a<0x68760) ||
           (a>=0x68398 && a<0x6847c) || (a>=0x6a868 && a<0x6b114) ||
           (a>=0x593d0 && a<0x59644) || (a>=0x6e81c && a<0x6ebd0) || (a>=0x59c84 && a<0x59d34) ||
           (a>=0x5ff30 && a<0x60040) || (a>=0x6def8 && a<0x6e4d8) || (a>=0x6e58c && a<0x6e6e4) ||
           (a>=0x69af0 && a<0x69cc4) || (a>=0x69cf0 && a<0x69d24) ||
           (a>=0x6a450 && a<0x6a860) || (a>=0x6baf0 && a<0x6bb7c) ||
           (a>=0x6b114 && a<0x6b2f8) || (a>=0x6890c && a<0x6898c) ||
           (a>=0x6aa10 && a<0x6ab44) || (a>=0x5992c && a<0x59c70) ||
           (a>=0x59d34 && a<0x59de8) || (a>=0x59290 && a<0x593f0) ||
           (a>=0x57f70 && a<0x57fa0) || (a>=0x57efc && a<0x57f14) ||
           (a>=0x54384 && a<0x54394) || (a>=0x27dbc && a<0x27ed0) ||
           (a>=0x842d0 && a<0x84b78) || (a>=0x5a518 && a<0x5a5b0) ||
           (a>=0x5bf5c && a<0x5c0bc) || (a>=0x5c250 && a<0x5c66c) ||
           (a>=0x55238 && a<0x55270) || (a>=0x5cb50 && a<0x5cc0c) ||
           (a>=0x5c68c && a<0x5c93c) || (a>=0x57d1c && a<0x57d4c) ||
           (a>=0x58368 && a<0x58980) || (a>=0x5b10c && a<0x5b1b4) || (a>=0x59e74 && a<0x59f98) ||
           (a>=0x69504 && a<0x69aa0) || (a>=0x54638 && a<0x547cc) || (a>=0x59660 && a<0x59708) ||
           (a>=0x68c14 && a<0x694e4) || (a>=0x6bca8 && a<0x6c128) || (a>=0x57f14 && a<0x57f6c) ||
           (a>=0x71830 && a<0x71878) || (a>=0x71100 && a<0x711d4) ||
           (a>=0x6d600 && a<0x6d934) || (a>=0x601e0 && a<0x60410) ||
           (a>=0x5e7c8 && a<0x5e82c) || (a>=0x73168 && a<0x73400) ||
           (a>=0x71268 && a<0x7141c) || (a>=0x71e94 && a<0x71f58) ||
           (a>=0x5fe78 && a<0x5ff20) || (a>=0x71448 && a<0x7180c) || (a>=0x71884 && a<0x71cb8) ||
           (a>=0x71048 && a<0x71100) || (a>=0x5a1a8 && a<0x5a1f8) ||
           (a>=0x71f64 && a<0x720c0) || (a>=0x68488 && a<0x684a4) ||
           (a>=0x57d74 && a<0x57d80) || (a>=0x60048 && a<0x601bc) || (a>=0x5cb34 && a<0x5cb50) ||
           (a>=0x5e850 && a<0x5e888) || (a>=0x71cfc && a<0x71e5c) ||
           (a>=0x57cfc && a<0x57d14) || (a>=0x57da4 && a<0x57dbc) ||
           (a>=0x684a4 && a<0x6863c) || (a>=0x6c188 && a<0x6c280) ||
           (a>=0x590c8 && a<0x59280) || (a>=0x6c528 && a<0x6c9a8) ||
           (a>=0x6a160 && a<0x6a3fc) || (a>=0x6ef6c && a<0x71038) || (a>=0x5c0e4 && a<0x5c20c) || (a>=0x6ca28 && a<0x6cf84) ||
           (a>=0x5b1c8 && a<0x5b268) || (a>=0x72c90 && a<0x73158) ||
           (a>=0x57d4c && a<0x57d70)) { execute_one(&cpu); continue; }
        if(which>=166 && which<=169 && (a==0xae510 || a==0xae76c)) {
            U dst=cpu.r[0],src=cpu.r[1],n=cpu.r[2];
            CHECK(n<=512 && dst>=BASE && dst<=STACK-n);
            if(a==0xae510) { CHECK(src>=BASE && src<=STACK-n); memcpy(ram+dst,ram+src,n); }
            else memset(ram+dst,src,n);
        } else if(a==0xae510 && (cpu.r[1]==0xb8fde || cpu.r[1]==0xb8fd4)) {
            CHECK(cpu.r[2]<=47 && cpu.r[0]>=STACK-256 && cpu.r[0]<STACK);
            memcpy(ram+cpu.r[0],ram+cpu.r[1],cpu.r[2]);
        } else if((a==0xae76c || a==0xae510) && cpu.r[0]>=0x510000 && cpu.r[0]<alloc_cursor) {
            CHECK(cpu.r[2]<=sizeof posts[0]);
            if(a==0xae76c) memset(ram+cpu.r[0],cpu.r[1],cpu.r[2]);
            else {
                CHECK((cpu.r[1]>=0x510000 && cpu.r[1]<alloc_cursor) || cpu.r[1]==PACKET+10 || cpu.r[1]==PACKET+13 || cpu.r[1]==0x42e661);
                memcpy(ram+cpu.r[0],ram+cpu.r[1],cpu.r[2]);
            }
        } else if(a==0xae76c && (cpu.r[2]==30 || cpu.r[2]==52 || cpu.r[2]==80) && cpu.r[0]>=STACK-256 && cpu.r[0]<STACK) {
            memset(ram+cpu.r[0],cpu.r[1],cpu.r[2]);
        } else if(a==0xae76c && (cpu.r[0]>=BASE+164 && cpu.r[0]<BASE+1664 && (cpu.r[2]==32 || cpu.r[2]==16))) {
            memset(ram+cpu.r[0],cpu.r[1],32);
        } else if(a==0xae76c && cpu.r[0]>=0x42d31a && cpu.r[0]<0x42dada && cpu.r[2]==16) {
            memset(ram+cpu.r[0],cpu.r[1],16);
        } else if(a==0xae510 && cpu.r[0]>=0x510000 && cpu.r[0]<alloc_cursor && cpu.r[1]==PACKET+13) {
            memcpy(ram+cpu.r[0],ram+cpu.r[1],cpu.r[2]);
        } else if(a==0xae76c && entry==0x2afa && cpu.r[0]>=STACK-256 && cpu.r[2]==96) {
            memset(ram+cpu.r[0],0,96);
        } else if(a==0xae76c) {
            CHECK(cpu.r[1]==0 && ((cpu.r[0]==0x4257b8 && cpu.r[2]==36) || (cpu.r[0]==0x41b740 && cpu.r[2]==14) ||
                (cpu.r[0]==0x42259c && cpu.r[2]==528)));
            memset(ram+cpu.r[0],0,cpu.r[2]);
        } else if(a==0xae510){
            CHECK(cpu.r[0]==0x42e864 && cpu.r[1]==PACKET && cpu.r[2]==r.available);
            memcpy(ram+cpu.r[0],ram+PACKET,cpu.r[2]);
        } else {
            compare(a,cpu.r);
            cpu.r[0]=device_value(a);
        }
        cpu.pc=cpu.r[14];
    }
    CHECK(seen==count && cpu.r[13]==STACK && !memcmp(p,ram+PACKET,sizeof p));
#endif
    if(which>=45 && which<=53) CHECK(!memcmp(config+30,ram+BASE+30,4));
    if(which>=64) CHECK(!memcmp(config+50,ram+BASE+50,100));
    CHECK(config[96]==ram[BASE+96]);
    if(which==139 || which==166) CHECK(!memcmp(s.group_ids,ram+0x42dbd4,sizeof s.group_ids));
#ifndef ARM_ORACLE
    if(which>=166) for(unsigned i=0;i<CONFIG_SIZE;i++) if(config[i]!=ram[BASE+i])
        fprintf(stderr,"config %u stock %x model %x\n",i,ram[BASE+i],config[i]);
#endif
    if(which>=202 && which<=203) {
        CHECK(!memcmp(records.extra,ram+0x42c672,3240));

    }
    if(which>=145) CHECK(!memcmp(ram+BASE,config,CONFIG_SIZE));
    if(which>=246) CHECK(!memcmp(ram+0x4224ec,records.module_record,96));
    if(which==224) CHECK(!memcmp(ram+0x41b750,records.catalog,54*8));
    sync_state(&s,0);
#ifndef ARM_ORACLE
    if(which<12 || which>=21) observe_route(p[4],entry,outer);
#endif
    cases++;
    for(unsigned i=0;i<4;i++) {
        unsigned offset=CHANNEL_BASE+indices[i]*67;
        CHECK(!memcmp(config+offset,ram+BASE+offset,67));
    }
}
/* Exercise the three-way result directly. A HOLD and a CLOSED can have
 * identical effects on the first tick while the carrier is inactive. */
static void check_squelch(void)
{
    static uint8_t config[CONFIG_SIZE];
    Codeplug b={.config=config,.size=sizeof config};
    Session s={.book=&b};
    entry=0x5cd50;
    seed=987;
    uint8_t *q=config+CHANNEL_BASE;
    for(trial=0;trial<65536;trial++) {
        unsigned mode=1+next(4),signal=next(100),noise=next(95);
        q[2]=mode; q[24]=next(5); q[25]=next(10); q[29]=next(3);
        unsigned hz=next(2)?435125001+next(34849999):145000000;
        memcpy(q+20,&hz,4);
        memcpy(ram+BASE+CHANNEL_BASE,q,67);
        ram[0x4176c2]=s.codec_mode=next(5);
        ram[0x4176af]=s.low_band=next(2);
        ram[0x41b6fa]=s.silent=next(10)==0;
        ram[0x41b713]=s.ref_select=next(2);
        ram[0x41b712]=s.second_reference=next(2);
        ram[0x400d7b]=s.sample_status=next(72);
        ram[0x4176bb]=s.option147=next(17);
        for(unsigned j=0;j<20;j++) ram[0x4257fa+j]=s.live_levels[j]=next(78);
        s.level_ref[0][0]=s.live_levels[1]; s.level_ref[0][1]=s.live_levels[11];
        ram[0x41b6ea]=s.level_ref[1][0]=next(72);
        ram[0x41b6e8]=s.level_ref[1][1]=next(72);
        for(unsigned j=0;j<4;j++) ram[(U[]){0x41b6e6,0x41b6e9,0x41b6e7,0x41b6e5}[j]]=s.ref_extra[j]=next(78);
        for(unsigned j=0;j<6;j++) ram[(unsigned[]){0x41b6d1,0x41b6cf,0x41b6cd,0x41b6d0,0x41b6ce,0x41b6cc}[j]]=s.ref_secondary[j]=next(78);
        write_mem(&cpu,0x417652,s.level_a=next(80),2);
        write_mem(&cpu,0x417650,s.level_b=next(80),2);
        write_mem(&cpu,0x4257e4,0,2);
        unsigned model=session_squelch(&s,signal,noise,mode);
#ifdef ARM_ORACLE
        unsigned stock=((U (*)(U,U,U))0x5cd50)(signal,noise,mode);
#else
        cpu.pc=0x5cd50; cpu.r[0]=signal; cpu.r[1]=noise; cpu.r[2]=mode;
        cpu.r[13]=STACK; cpu.r[14]=END;
        for(unsigned steps=0;cpu.pc!=END;steps++) {
            CHECK(steps<1000 && !cpu.stop);
            execute_one(&cpu);
        }
        unsigned stock=cpu.r[0];
        if(stock!=model) fprintf(stderr,"mode %u variant %u width %u step %u signal %u noise %u status %u ref %u/%u stock %u model %u\n",
            mode,s.codec_mode,q[24],q[25],signal,noise,s.sample_status,s.ref_select,s.second_reference,stock,model);
#endif
        CHECK(stock==model);
        CHECK(read_mem(&cpu,0x417652,2)==s.level_a && read_mem(&cpu,0x417650,2)==s.level_b);
    }
}

/* Exercise 0x54198 independently of the ready and settings paths. */
static void check_link_record(void)
{
    static uint8_t config[CONFIG_SIZE];
    Codeplug book={.config=config,.size=sizeof config};
    Session s={.book=&book};
    entry=0x54198;
    for(unsigned i=0;i<256;i++) {
        uint8_t *q=config+CHANNEL_BASE+i*CHANNEL_SIZE;
        q[0]=i+1; q[1]=i==255; q[38]=i%201;
    }
    for(unsigned i=0;i<200;i++) {
        uint8_t *p=config+CONTACT_BASE+i*CONTACT_SIZE;
        p[1]=i%4; p[18]=i; p[19]=71; p[20]=42; p[21]=7;
    }
    memcpy(ram+BASE,config,sizeof config);
    for(trial=0;trial<4096;trial++) {
        unsigned index=trial%256,slot=trial/7%32;
        unsigned offset=CHANNEL_BASE+index*CHANNEL_SIZE+43;
        config[offset]=ram[BASE+offset]=trial%17?slot+1:0;
        uint8_t *p=config+7168+26*slot;
        p[0]=trial%35; p[2]=trial%3;
        unsigned id=trial%2?0:trial%259;
        p[3]=id; p[4]=id>>8;
        for(unsigned j=5;j<=9;j++) p[j]=trial+j;
        memcpy(ram+BASE+7168+26*slot,p,26);
        for(unsigned i=0;i<4;i++) config[82+i]=ram[BASE+82+i]=trial+31*i;
        memset(ram+0x4257b8,0xa5,36);
        session_load_link(&s,index);
#ifdef ARM_ORACLE
        ((void (*)(U))0x54198)(index);
#else
        cpu.pc=entry; cpu.r[0]=index; cpu.r[13]=STACK; cpu.r[14]=END;
        for(unsigned step=0;cpu.pc!=END;step++) {
            CHECK(!cpu.stop && step<50000);
            if(cpu.pc==0xae76c) {
                CHECK(cpu.r[0]==0x4257b8 && !cpu.r[1] && cpu.r[2]==36);
                memset(ram+0x4257b8,0,36); cpu.pc=cpu.r[14];
            } else execute_one(&cpu);
        }
#endif
        CHECK(!memcmp(ram+0x4257b8,s.link_record,36));
    }
}

int main(void)
{
#ifndef ARM_ORACLE
    load_constants(&cpu);
#endif
    /* Synthetic, nonzero DCS and CTCSS lookup tables in startup RAM. */
    for(unsigned i=0;i<104*4+51*2;i++) ram[0x400208+i]=1+(i*71)%255;
    check_link_record();
    check_squelch();
    static const struct { unsigned first,last,iterations; } batches[]={
        {246,260,256},{244,245,3200},
        {231,243,192},
        {225,230,240},{219,224,144},{204,218,120},{198,203,112},
        {189,197,168},{187,188,480},{170,186,480},{166,169,720},
        {164,165,1080},{160,163,1080},{153,159,1680},{145,152,1240},
        {137,144,1120},{126,136,1248},{119,125,1152},{112,118,1920},
        {99,111,1440},{84,98,1728},{64,83,768},{54,63,2048},
        {45,53,1536},{39,44,1440},{38,38,4080},{37,37,3360},
        {34,36,2400},{33,33,4800},{24,32,2040},{17,23,3520},
    };
    for(unsigned i=0;i<sizeof batches/sizeof batches[0];i++) {
        seed=1871;
        for(trial=0;trial<batches[i].iterations;trial++)
            for(unsigned k=batches[i].first;k<=batches[i].last;k++) exercise(k);
    }
    seed=1871;
    for(trial=0;trial<32;trial++) { exercise(15); exercise(16); }
    for(trial=0;trial<12800;trial++) exercise(14);
    for(trial=0;trial<18360;trial++) exercise(12);
    for(trial=0;trial<6400;trial++) exercise(13);
    for(trial=0;trial<65536;trial++) { for(int i=0;i<10;i++) exercise(i); }
    for(trial=0;trial<4096;trial++) { exercise(10); exercise(11); }
    for(trial=0;trial<512;trial++) exercise(219);
    CHECK(cases==970448);
#ifdef ARM_ORACLE
    print("4096 link records + 65536 squelch decisions + 970448 stock ARM SP channel and call/scan/power cases agree with C\ndone\n");
#else
    const char *trace=getenv("FM100_SESSION_TRACE");
    if(trace) export_routes(trace);
    puts("4096 link records + 65536 squelch decisions + 970448 channel change and call/scan/power cases matched translated ARM");
#endif
    return 0;
}

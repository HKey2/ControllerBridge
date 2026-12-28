#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "pico/bootrom.h"
#include "pico/unique_id.h"
#include "hardware/clocks.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "controller_bridge.h"
#include "xinput_wired.h"
#include "xinput_portal.h"
#include "host_output.h"
#include "switch_output.h"
#include "gamecube_output.h"
#include "xinput_feedback.h"
#include "switch_protocols.h"
#include "controller_feedback.h"
#include "egret_switch_profile.h"
#include "profile_runtime.h"
#include "profile_button.h"
#include "controller_mouse.h"
#include "status_led.h"
#include "status_oled.h"
#include "firmware_version.h"
#include <stdatomic.h>
#include <string.h>

#define EVENT_COUNT 128
enum { CMD_INFO=1,CMD_GET_CONFIG,CMD_SET_CONFIG,CMD_SAVE_CONFIG,CMD_START,CMD_STOP,
       CMD_SELECT_SNAPSHOT,CMD_READ_SNAPSHOT,CMD_BOOTSEL,CMD_ARM_BOOT,CMD_REBOOT=14,CMD_LED=31,CMD_BUTTON=34,CMD_MOUSE=36,CMD_MOUSE_WIRE=38,CMD_APPLY_OUTPUT=46,CMD_FIRMWARE=47,CMD_DIRECTION_KEYS=49,CMD_DIRECTION_TIMING=51,CMD_DIRECTION_SETTINGS=52,CMD_SAVE_DIRECTION_SETTINGS=53,CMD_HOST_OUTPUT=54,CMD_RUMBLE=55,CMD_CALIBRATION_QUIET=56 };
_Static_assert(UPR_CMD_PROFILE_ID>CMD_LED,"Profile identity command must not overlap application commands");
enum { MEASURE_IDLE,MEASURE_STARTING,MEASURE_RUNNING,MEASURE_STOPPING };
static uc_event events[EVENT_COUNT];
static atomic_uint event_head,event_tail,event_dropped;
static ub_configuration config;
static udk_settings direction_settings=UDK_DEFAULT_SETTINGS;
static bool direction_setting_saved;
static uint8_t active_output_interval;
static xw_clock xinput_clock;
static xw_portal configuration_portal;
static pico_unique_board_id_t configuration_device_id;
static uint8_t active_output_options;
static uint8_t active_host_mode;
static uint32_t active_pro_profile_crc,pro_current_crc;
static uint8_t active_gyro_axes;
static bool pro_reply_flight,pro_input_changed;
static uh_output host_output;
static atomic_bool xinput_accepted;
static um_queue mouse_queue;
static um_flight mouse_flight;
static uint8_t last_mouse_output[UM_REPORT_BYTES];
static bool mouse_flight_valid,mouse_was_ready;
static uint32_t mouse_drops_begin,mouse_button_drops_begin;
static uint32_t mouse_flushes_begin,mouse_input_x_begin,mouse_input_y_begin,mouse_acked_x_begin,mouse_acked_y_begin;
static uint32_t last_mouse_ack_sequence,last_mouse_armed_sequence,last_mouse_poll_ack;
static uint8_t output_configuration[XW_COMBINED_CONFIGURATION_BYTES];
static bool input_ready,oled_work;
static uc_statistics host_stats;
static ub_queue outgoing;
static ub_direction_pulse direction_pulse;
static ub_frame flight;
static upr_analog_plan flight_analog_plan;
static uint32_t flight_analog_epoch;
static bool flight_valid,pad_was_ready;
static uint32_t direction_generated,direction_enqueued,direction_pressed,direction_released,direction_dropped,direction_blocked;
static void reset_output(uint32_t timestamp);
static void process_standard_ack(void),process_button_ack(void);
static void schedule_standard_output(void),schedule_button_output(void);
static void standard_input_tasks(void),button_input_tasks(void);
static void handle_standard_input(const uc_event *e),handle_button_input(const uc_event *e);
static void (*process_ack)(void)=process_standard_ack;
static void (*schedule_output)(void)=schedule_standard_output;
static void (*input_tasks)(void)=standard_input_tasks;
static void (*handle_input)(const uc_event *e)=handle_standard_input;
static bool (*receive_feedback)(const uint8_t *,uint16_t,void *)=xfo_receive;
static uint32_t input_sequence,raw_reports,last_ack_sequence,last_armed_sequence;
static uint8_t last_raw[4];
static atomic_bool ack_pending,command_pending;
static atomic_bool mouse_ack_pending;
static uint32_t ack_cookie,ack_time;
static uint32_t mouse_ack_cookie,mouse_ack_time;
static bool ack_success;
static bool mouse_ack_success;
static uint8_t command[64],response[64]={'U','C','2','R',1};
static uint32_t response_revision;
static ub_snapshot measurement,selected_snapshot;
static bool measurement_valid,selected_valid,saved_valid,save_pending;
static uint32_t phase,duration_us,drops_begin,last_poll_ack,boot_capture_ms,ready_since;
static uint32_t start_not_before;
static bool start_request_pending;
static bool auto_save;
static uint32_t reboot_at;
static bool reboot_to_bootsel;
static bool output_change_requested,output_disconnected;
static uint32_t output_change_at;
static profile_button boot_button;
static uint32_t profile_switches,selection_save_at,selection_save_failures,selection_save_max_us;
static bool measuring(void) { return phase==MEASURE_RUNNING || phase==MEASURE_STOPPING; }
static bool mouse_mode(void) { return (active_output_options&UM_MOUSE)!=0; }
static uint8_t effective_host_selection(uint8_t options) {
    return (direction_settings.host_mode==UH_SWITCH_PRO || direction_settings.host_mode==UH_GAMECUBE) && (options&UM_MOUSE)?UH_SWITCH:direction_settings.host_mode;
}
static bool combined_mode(void) { return (active_output_options&UM_COMBINED)!=0; }
static bool mouse_output_ready(void) { return combined_mode()?ud_secondary_ready():ud_ready(); }
bool status_oled_mouse_totals(oled_mouse_totals *out) {
    if(!input_ready || !mouse_mode() || !upr_mouse_ready() || !mouse_output_ready())return false;
    *out=(oled_mouse_totals){mouse_queue.acked_x,mouse_queue.acked_y,mouse_queue.epoch};return true;
}
static bool cancel_mouse_repeat(void) { return combined_mode()?ud_secondary_cancel_repeat():ud_cancel_repeat(); }
static bool load_snapshot(ub_snapshot *s) {
    memset(s,0,sizeof(*s));
    if(!ub_store_load(1,s,sizeof(*s)))return false;
    return s->magic==0x4d324355 && s->version==UB_VERSION && s->bytes==sizeof(*s);
}

static void host_event(const uc_event *e,void *context) {
    (void)context;
    unsigned write=atomic_load_explicit(&event_head,memory_order_relaxed),next=(write+1)%EVENT_COUNT;
    if(next==atomic_load_explicit(&event_tail,memory_order_acquire)) {
        atomic_fetch_add_explicit(&event_dropped,1,memory_order_relaxed); return;
    }
    events[write]=*e; atomic_store_explicit(&event_head,next,memory_order_release);
}
static bool next_event(uc_event *e) {
    unsigned read=atomic_load_explicit(&event_tail,memory_order_relaxed);
    if(read==atomic_load_explicit(&event_head,memory_order_acquire))return false;
    *e=events[read]; atomic_store_explicit(&event_tail,(read+1)%EVENT_COUNT,memory_order_release); return true;
}
static void host_core(void) {
    // OLED installation and the USB-A resistor configuration are independent.
    // Try Full Speed first; USB signals authorize only the optional LS fallback.
    uc_host_options options={.dp_pin=12,.event=host_event,.sense_speed=true}; uc_host_run(&options);
}
static uint16_t get_feature(uint8_t *data,uint16_t capacity,void *context) {
    (void)context; unsigned n=capacity<64?capacity:64; memcpy(data,response,n); return n;
}
static void set_feature(const uint8_t *data,uint16_t length,void *context) {
    (void)context;
    if(length!=64 || memcmp(data,"UC2C",4) || data[4]!=1 || atomic_load_explicit(&command_pending,memory_order_relaxed))return;
    memcpy(command,data,64); atomic_store_explicit(&command_pending,true,memory_order_release);
}
static int host_control_read(const uint8_t setup[8],uint8_t *data,uint16_t capacity,void *context) {
    int result=-1;
    if(!combined_mode())result=xw_portal_read(&configuration_portal,setup,data,capacity,time_us_32(),
        atomic_load_explicit(&command_pending,memory_order_relaxed),response,response_revision,set_feature,context);
    if(result==-1)result=(combined_mode()?xw_composite_control_read:xw_control_read)(setup,data,capacity,context);
    if(result>=0 && uh_xinput_control(setup))atomic_store_explicit(&xinput_accepted,true,memory_order_release);
    return result;
}
static bool host_output_received(const uint8_t *data,uint16_t length,void *context) {
    (void)context;
    if(uh_xinput_output(data,length))atomic_store_explicit(&xinput_accepted,true,memory_order_release);
    return receive_feedback(data,length,context);
}
static void input_complete(uint32_t cookie,uint32_t time_us,bool acked,void *context) {
    (void)context;
    // Only one hardware packet can be outstanding. Main consumes this event
    // before arming another, so the mailbox cannot overwrite an earlier ACK.
    if(acked && active_host_mode==UH_XINPUT)atomic_store_explicit(&xinput_accepted,true,memory_order_release);
    ack_cookie=cookie; ack_time=time_us; ack_success=acked;
    atomic_store_explicit(&ack_pending,true,memory_order_release);
}
static void mouse_complete(uint32_t cookie,uint32_t time_us,bool acked,void *context) {
    (void)context;
    // A separate mailbox prevents a mouse completion from overwriting a pad ACK.
    mouse_ack_cookie=cookie;mouse_ack_time=time_us;mouse_ack_success=acked;
    atomic_store_explicit(&mouse_ack_pending,true,memory_order_release);
}
static bool in_window(uint32_t timestamp) {
    return measuring() && (int32_t)(timestamp-measurement.start_us)>=0;
}
static void summary_add(ub_summary *s,uint32_t us) {
    if(!s->count || us<s->minimum)s->minimum=us;
    if(us>s->maximum)s->maximum=us;
    s->count++;s->sum+=us;
}
static void record_mouse_buttons(uint8_t old,uint8_t buttons,bool acked,bool moving) {
    if(!measuring() || old==buttons)return;
    ub_mouse_button_snapshot *s=&measurement.mouse_buttons;
    if(acked)s->acked_edges++;
    else { s->input_edges++;if(moving)s->moving_edges++; }
    for(unsigned i=0;i<2;++i)if((old^buttons)&(1u<<i)) {
        if(buttons&(1u<<i)) { if(acked)s->acked_down[i]++;else s->input_down[i]++; }
        else { if(acked)s->acked_up[i]++;else s->input_up[i]++; }
    }
}
static void process_mouse_ack(uint32_t cookie,uint32_t time,bool success) {
        if(!mouse_flight_valid || mouse_flight.sequence!=cookie)return;
        if(success) {
            if(measuring())measurement.mouse_buttons.wire_formats|=mouse_flight.wide?2u:1u;
            record_mouse_buttons(mouse_queue.acked_buttons,mouse_flight.report.buttons,true,false);
            if(mouse_flight.button_queued && in_window(mouse_flight.button_time))
                summary_add(&measurement.mouse_buttons.click_ack,time-mouse_flight.button_time);
            um_ack(&mouse_queue,&mouse_flight);
            if(measuring()) {
                if(combined_mode()) {
                    measurement.dual.mouse_acks++;
                    measurement.dual.mouse_buttons_acked|=mouse_flight.report.buttons;
                    if(last_mouse_poll_ack)summary_add(&measurement.dual.mouse_gap,time-last_mouse_poll_ack);
                    if(mouse_flight.queued)measurement.dual.mouse_transitions++;
                    if(mouse_flight.queued && mouse_flight.sequence!=last_mouse_ack_sequence && in_window(mouse_flight.time))
                        summary_add(&measurement.dual.mouse_ack,time-mouse_flight.time);
                } else {
                    if(last_mouse_poll_ack)ub_hist_add(&measurement.poll_gap,time-last_mouse_poll_ack);
                    if(mouse_flight.queued)measurement.counts.transitions_acked++;
                    if(mouse_flight.queued && mouse_flight.sequence!=last_mouse_ack_sequence && in_window(mouse_flight.time)) {
                        measurement.counts.fresh_acked++;ub_hist_add(&measurement.ack,time-mouse_flight.time);
                        ub_hist_add(&measurement.transition_ack,time-mouse_flight.time);
                    } else measurement.counts.repeat_acked++;
                }
                last_mouse_poll_ack=time;
            }
            last_mouse_ack_sequence=mouse_flight.sequence;
        } else { um_flush(&mouse_queue,mouse_queue.buttons);upr_mouse_reset(); }
        mouse_flight_valid=false;
}
static void process_standard_ack(void) {
    if(atomic_exchange_explicit(&mouse_ack_pending,false,memory_order_acquire))
        process_mouse_ack(mouse_ack_cookie,mouse_ack_time,mouse_ack_success);
    if(!atomic_exchange_explicit(&ack_pending,false,memory_order_acquire))return;
    if(mouse_mode()&&!combined_mode()) {
        process_mouse_ack(ack_cookie,ack_time,ack_success);return;
    }
    if(pro_reply_flight && !ack_cookie) {
        if(active_host_mode==UH_GAMECUBE)gco_reply_complete(ack_success);else spo_reply_complete(ack_success);
        pro_reply_flight=false;return;
    }
    if(!flight_valid || flight.sequence!=ack_cookie)return;
    uint8_t direction_edge=ub_direction_complete(&direction_pulse,flight.direction_key,flight.sequence,ack_time,ack_success);
    if(ack_success) {
        upr_analog_ack(flight_analog_epoch,&flight_analog_plan,ack_time);
        if(direction_edge>=1 && direction_edge<=4)direction_pressed++;
        else if(direction_edge>=0x81 && direction_edge<=0x84)direction_released++;
        if(measuring()) {
            if(combined_mode())measurement.dual.pad_acked|=flight.report.buttons0|((uint32_t)flight.report.buttons1<<8);
            if(last_poll_ack)ub_hist_add(&measurement.poll_gap,ack_time-last_poll_ack);
            last_poll_ack=ack_time;
            if(flight.transition)measurement.counts.transitions_acked++;
            if(flight.sequence && flight.sequence!=last_ack_sequence && in_window(flight.received_us)) {
                measurement.counts.fresh_acked++; ub_hist_add(&measurement.ack,ack_time-flight.received_us);
                if(flight.transition)ub_hist_add(&measurement.transition_ack,ack_time-flight.received_us);
            } else measurement.counts.repeat_acked++;
        }
        last_ack_sequence=flight.sequence;
    }
    flight_valid=false;
}
static void schedule_mouse(void) {
    bool ready=mouse_output_ready();
    if(!ready) {
        if(mouse_was_ready) {
            // A suspended/reset host must not receive accumulated old motion.
            if(mouse_flight_valid && cancel_mouse_repeat())mouse_flight_valid=false;
            um_flush(&mouse_queue,mouse_queue.buttons);upr_mouse_reset();
        }
        mouse_was_ready=false;return;
    }
    mouse_was_ready=true;
    if(atomic_load_explicit(combined_mode()?&mouse_ack_pending:&ack_pending,memory_order_acquire))return;
    if(mouse_flight_valid) {
        if(!mouse_flight.queued && um_pending(&mouse_queue)) {
            if(!cancel_mouse_repeat())return;
            mouse_flight_valid=false;
        } else return;
    }
    bool wide=ud_mouse_protocol(combined_mode())==1;
    um_next_wide(&mouse_queue,&mouse_flight,wide);
    uint32_t armed;
    uint8_t wire[UM_REPORT_BYTES];um_encode(&mouse_flight.report,wide,wire);
    if(ud_mouse_send(combined_mode(),wide,wire,sizeof(wire),mouse_flight.sequence,&armed)) {
        mouse_flight_valid=true;memcpy(last_mouse_output,wire,sizeof(wire));
        if(mouse_flight.queued && mouse_flight.sequence!=last_mouse_armed_sequence && in_window(mouse_flight.time)) {
            if(combined_mode())summary_add(&measurement.dual.mouse_ready,armed-mouse_flight.time);
            else {
                ub_hist_add(&measurement.ready,armed-mouse_flight.time);
                ub_hist_add(&measurement.transition_ready,armed-mouse_flight.time);
            }
        }
        last_mouse_armed_sequence=mouse_flight.sequence;
    }
}
static void schedule_standard_output(void) {
    if(mouse_mode()) { schedule_mouse();if(!combined_mode())return; }
    if(!ud_ready()) {
        if(pad_was_ready && upr_direction_enabled())reset_output(time_us_32());
        pad_was_ready=false;return;
    }
    if(!pad_was_ready)xinput_clock.next_report=time_us_32();
    pad_was_ready=true;
    // Expiration is an ordered input edge, even while earlier frames wait for ACK.
    // Never replace the historical masks already queued for quick reversals.
    uint32_t hold_now=time_us_32();uint8_t hold_now_mask=upr_hold_directions(hold_now);
    if(outgoing.have_latest && outgoing.latest.hold_directions!=hold_now_mask) {
        ub_frame release=outgoing.latest;release.hold_directions=hold_now_mask;
        release.received_us=hold_now;release.sequence=++input_sequence;
        ub_queue_push(&outgoing,&release);
    }
    if(atomic_load_explicit(&ack_pending,memory_order_acquire))return;
    // Ordinary interval-0 profiles retain the reference 11 ms producer.
    // Gyro/rumble and explicit intervals avoid that backlog; IN stays host-paced.
    if(active_host_mode==UH_SWITCH_PRO) {
        if(pro_reply_flight)return;
        const uint8_t *reply=spo_reply();
        if(reply) {
            if(flight_valid) {
                if(flight.transition || !ud_cancel_repeat())return;
                flight_valid=false;
            }
            uint32_t armed;
            if(ud_send(reply,64,0,&armed)) { spo_reply_started();pro_reply_flight=true; }
            return;
        }
    }
    if(active_host_mode==UH_GAMECUBE) {
        if(pro_reply_flight)return;
        unsigned reply_length;const uint8_t *reply=gco_reply(&reply_length);
        if(reply || !gco_polling()) {
            if(flight_valid) { if(!ud_cancel_repeat())return;flight_valid=false; }
            uint32_t armed;
            if(reply && ud_send(reply,reply_length,0,&armed)) { gco_reply_started();pro_reply_flight=true; }
            return;
        }
    }
    if(active_host_mode==UH_XINPUT && !xw_report_due(&xinput_clock,time_us_32()))return;
    bool from_queue=ub_queue_depth(&outgoing)!=0;
    ub_frame next;
    if(from_queue)next=outgoing.pending[outgoing.read];
    else {
        if(outgoing.have_latest)next=outgoing.latest;
        else { memset(&next,0,sizeof(next));sw_neutral(&next.report); }
        next.transition=false;next.hold_directions=upr_hold_directions(time_us_32());
    }
    // Hold state belongs to the queued input edge; preserve quick reversals/releases.
    um_hold_overlay(next.hold_directions,upr_direction_settings()->targets,&next.report);
    // Overlay the chosen generated target. Other buttons, axes and the mouse
    // endpoint retain their independent scheduling.
    uint8_t active_direction=direction_pulse.phase!=UB_DIRECTION_IDLE && direction_pulse.level?
        (uint8_t)(direction_pulse.level-1):direction_pulse.pending[direction_pulse.read].direction;
    if(ub_direction_pending_frames(&direction_pulse) && ub_direction_blocked(&next.report,active_direction,udk_source_targets(upr_direction_settings(),
        direction_pulse.phase!=UB_DIRECTION_IDLE?direction_pulse.source:direction_pulse.pending[direction_pulse.read].source)))direction_blocked++;
    ub_direction_prepare(&direction_pulse,time_us_32(),direction_settings.hold_ms*1000u,direction_settings.wait_ms*1000u,upr_direction_settings()->targets,upr_direction_settings()->paddle_targets,&next);
    // Use current virtual axes even when the ordinary state queue is empty.
    // Overlays never enter that queue, so stopping/switching restores its base axes.
    upr_rolling_overlay(time_us_32(),&next.report);
    upr_analog_plan analog_plan={0};
    uint32_t horizon=(uint32_t)active_output_interval*1000u;
    if(active_host_mode==UH_XINPUT && !config.output_interval_ms)horizon=12000u;
    if(horizon<1000u)horizon=1000u;
    // Virtual Cursor(Analog) supports Switch S and XInput. Pro subcommand
    // replies carry their own axes and do not use the virtual-position tracker.
    uint32_t analog_epoch=active_host_mode==UH_SWITCH_PRO?0:
        upr_analog_prepare(time_us_32(),horizon,&next.report,&analog_plan);
    if(flight_valid) {
        if(!flight.transition && (from_queue || next.direction_key || flight.direction_level!=next.direction_level ||
            flight.hold_directions!=next.hold_directions || memcmp(&flight.report,&next.report,sizeof(next.report)) ||
            (analog_epoch && (flight_analog_epoch!=analog_epoch ||
                !upr_analog_plan_equal(&flight_analog_plan,&analog_plan))))) {
            if(!ud_cancel_repeat())return;
            if(measuring())measurement.counts.repeats_replaced++;
            flight_valid=false;
        } else return;
    }
    flight=next;
    if(flight.direction_key)flight.sequence=++input_sequence;
    uint32_t armed;
    uint8_t encoded[64];
    const uint8_t *wire=(const uint8_t *)&flight.report;unsigned length=SW_REPORT_BYTES;
    if(active_host_mode==UH_XINPUT) { xw_encode(&flight.report,encoded);wire=encoded;length=XW_REPORT_BYTES; }
    else if(active_host_mode==UH_SWITCH_PRO) { spo_encode(&flight.report,encoded,time_us_32());wire=encoded;length=64; }
    else if(active_host_mode==UH_GAMECUBE) { gc_encode(&flight.report,encoded);wire=encoded;length=GC_REPORT_BYTES; }
    bool sent=ud_send(wire,length,flight.sequence,&armed);
    if(sent) {
        flight_analog_epoch=analog_epoch;flight_analog_plan=analog_plan;
        if(active_host_mode==UH_XINPUT)xw_report_sent(&xinput_clock,armed);
        if(from_queue) { ub_frame consumed; ub_queue_pop(&outgoing,&consumed); }
        ub_direction_sent(&direction_pulse,flight.direction_key,flight.sequence);
        flight_valid=true;
        if(flight.sequence && flight.sequence!=last_armed_sequence && in_window(flight.received_us)) {
            ub_hist_add(&measurement.ready,armed-flight.received_us);
            if(flight.transition)ub_hist_add(&measurement.transition_ready,armed-flight.received_us);
        }
        last_armed_sequence=flight.sequence;
    }
}
static void begin_measurement(uint32_t time_us) {
    memset(&measurement,0,sizeof(measurement));
    measurement.magic=0x4d324355; measurement.version=UB_VERSION; measurement.bytes=sizeof(measurement);
    measurement.start_us=time_us; measurement.configuration=config; measurement.host_begin=host_stats;
    measurement.configuration.output_options=active_output_options;
    measurement.counts.reserved[0]=upr_active_slot()==255?0:upr_active_slot()+1;
    measurement.counts.reserved[1]=upr_profile_crc();measurement.counts.reserved[2]=upr_bank_generation();
    ud_statistics_get(&measurement.device_begin);
    ub_hist_reset(&measurement.mapping,2); ub_hist_reset(&measurement.ready,8);
    ub_hist_reset(&measurement.ack,64); ub_hist_reset(&measurement.poll_gap,64);
    ub_hist_reset(&measurement.transition_ready,64); ub_hist_reset(&measurement.transition_ack,64);
    drops_begin=atomic_load(&event_dropped); outgoing.drops=0; outgoing.max_depth=ub_queue_depth(&outgoing);
    mouse_drops_begin=mouse_queue.drops;mouse_queue.max_depth=mouse_queue.pending_sources;
    mouse_button_drops_begin=mouse_queue.button_drops;mouse_queue.button_max_depth=mouse_queue.button_count;
    mouse_flushes_begin=mouse_queue.flushes;mouse_input_x_begin=mouse_queue.input_x;mouse_input_y_begin=mouse_queue.input_y;
    mouse_acked_x_begin=mouse_queue.acked_x;mouse_acked_y_begin=mouse_queue.acked_y;
    if(combined_mode())measurement.dual.magic=0x314f5544; // DUO1
    measurement.dual.reserved=0;
    if(mouse_mode()) {
        measurement.mouse_buttons.magic=0x3154424d; // MBT1
        measurement.mouse_buttons.input_initial=mouse_queue.buttons;
        measurement.mouse_buttons.acked_initial=mouse_queue.acked_buttons;
    }
    last_poll_ack=last_mouse_poll_ack=0; measurement_valid=false; phase=MEASURE_RUNNING;
}
static void end_measurement(uint32_t time_us) {
    measurement.end_us=time_us; measurement.host_end=host_stats;
    ud_statistics_get(&measurement.device_end);
    measurement.counts.raw_queue_drop=atomic_load(&event_dropped)-drops_begin;
    measurement.counts.transition_queue_drop=outgoing.drops;
    measurement.counts.max_depth=outgoing.max_depth;
    memcpy(measurement.last_raw,last_raw,4);
    if(outgoing.have_latest)memcpy(measurement.last_output,&outgoing.latest.report,8);
    measurement.flags=5; measurement_valid=true; phase=MEASURE_IDLE;
    if(combined_mode()) {
        measurement.flags|=16;
        measurement.dual.mouse_drops=mouse_queue.drops-mouse_drops_begin;
        measurement.dual.mouse_flushes=mouse_queue.flushes-mouse_flushes_begin;
        measurement.dual.mouse_max_depth=mouse_queue.max_depth;
        measurement.dual.input_x=mouse_queue.input_x-mouse_input_x_begin;measurement.dual.input_y=mouse_queue.input_y-mouse_input_y_begin;
        measurement.dual.acked_x=mouse_queue.acked_x-mouse_acked_x_begin;measurement.dual.acked_y=mouse_queue.acked_y-mouse_acked_y_begin;
    } else if(mouse_mode()) {
        measurement.flags|=8;
        measurement.counts.transition_queue_drop=mouse_queue.drops-mouse_drops_begin;
        measurement.counts.max_depth=mouse_queue.max_depth;
        memset(measurement.last_output,0,8);memcpy(measurement.last_output,last_mouse_output,sizeof(last_mouse_output));
    }
    if(mouse_mode()) {
        measurement.mouse_buttons.dropped_edges=mouse_queue.button_drops-mouse_button_drops_begin;
        measurement.mouse_buttons.max_depth=mouse_queue.button_max_depth;
        measurement.mouse_buttons.pending=mouse_queue.button_count;
    }
    save_pending=auto_save;
}
static void feedback_stop(void) {
    ucf_calibration_cancel();
    if(active_host_mode==UH_SWITCH_PRO)spo_stop();
    else if(active_host_mode==UH_XINPUT)xfo_stop();
}
static void reset_output(uint32_t timestamp) {
    upr_release_toggles();
    ucf_calibration_cancel();
    if(active_host_mode==UH_XINPUT)xfo_stop();
    active_gyro_axes=upr_gyro_axes();
    xw_set_responsive(&xinput_clock,active_gyro_axes || (upr_rumble_enabled() && !mouse_mode()),timestamp);
    if(active_host_mode==UH_SWITCH_PRO) {
        pro_current_crc=upr_profile_crc();
        if(active_pro_profile_crc!=pro_current_crc)spo_stop();
    }
    ub_direction_reset(&direction_pulse);
    upr_mouse_reset();
    if(mouse_mode()) {
        if(mouse_flight_valid && cancel_mouse_repeat())mouse_flight_valid=false;
        um_flush(&mouse_queue,0);if(!combined_mode())return;
    }
    if(flight_valid && ud_cancel_repeat())flight_valid=false;
    ub_queue_reset(&outgoing);
    ub_frame neutral={.received_us=timestamp,.sequence=++input_sequence};sw_neutral(&neutral.report);
    ub_queue_push(&outgoing,&neutral);
}
static bool profile_output_matches(void) {
    uint8_t desired=upr_output_options();
    bool xgamepad=host_output.active==UH_XINPUT &&
        (!(desired&UM_MOUSE) || (desired&UM_COMBINED));
    return host_output.selected==effective_host_selection(desired) && active_host_mode==host_output.active &&
        (active_host_mode!=UH_SWITCH_PRO || (!pro_input_changed && active_pro_profile_crc==pro_current_crc)) &&
        (desired&(UM_MOUSE|UM_COMBINED))==(active_output_options&(UM_MOUSE|UM_COMBINED)) &&
        (!xgamepad || xinput_clock.requested_interval==upr_input_interval());
}
static bool request_profile_output(uint32_t now) {
    uint8_t desired=upr_output_options();
    if(phase==MEASURE_IDLE && !output_disconnected && profile_output_matches()) {
        // Button routing does not change USB descriptors. Release the old
        // interpretation before accepting reports under the new one.
        if(desired!=active_output_options) { active_output_options=desired;reset_output(now); }
        output_change_requested=false;return false;
    }
    feedback_stop();
    output_change_requested=true;output_change_at=now+250000;
    return true;
}
static bool boot_controls_idle;
static uint32_t switch_inputs,last_switch_keys;
static profile_hotkey hotkey;
static uint32_t __not_in_flash_func(switch_keys)(void) {
    uint32_t keys=upr_switch_keys();
    if(keys!=last_switch_keys) { memset(&hotkey,0,sizeof(hotkey));memset(&boot_button,0,sizeof(boot_button));last_switch_keys=keys; }
    return keys;
}
static bool __not_in_flash_func(switch_available)(void) {
    return input_ready && ud_ready() && phase==MEASURE_IDLE && !output_change_requested && upr_group_count()>1;
}
static void cycle_profile(uint32_t now) {
    bool had_direction_keys=upr_direction_enabled();
    if(!upr_cycle_profile())return;
    active_gyro_axes=upr_gyro_axes();
    xw_set_responsive(&xinput_clock,active_gyro_axes || (upr_rumble_enabled() && !mouse_mode()),now);
    if(active_host_mode==UH_SWITCH_PRO)pro_current_crc=upr_profile_crc();
    feedback_stop();
    config.input_interval_ms=upr_input_interval();profile_switches++;
    // Preserve the chord's already queued press before releasing the old mapping.
    ub_frame neutral={.received_us=now,.sequence=++input_sequence};sw_neutral(&neutral.report);
    if(mouse_mode() || had_direction_keys || upr_direction_enabled())reset_output(now);else ub_queue_push(&outgoing,&neutral);
    switch_inputs=upr_switch_inputs();boot_controls_idle=switch_inputs==0 && upr_switch_released();
    // A different mapping may expose buttons that were already held. Seed the
    // edge history from observed source values; remapping is not a physical edge.
    hotkey=(profile_hotkey){.previous=switch_inputs&upr_switch_keys(),.initialized=true};
    selection_save_at=now+100000;status_led_profile(upr_profile_number());
    request_profile_output(now);
}
static void __not_in_flash_func(hotkey_task)(uint32_t now) {
    uint32_t keys=switch_keys();
    if(keys && ph_update(&hotkey,now,switch_available(),keys,switch_inputs))cycle_profile(now);
}
static void __not_in_flash_func(boot_button_task)(uint32_t now) {
    uint32_t keys=switch_keys();
    bool available=switch_available() && !status_led_profile_busy();
    bool eligible=available && !keys && boot_controls_idle;
    bool enabled=pb_allow_sampling(&boot_button,now,eligible),pressed;uint32_t sampled;
    if(uc_bootsel_poll(enabled,&pressed,&sampled) && pb_sample(&boot_button,sampled,pressed))cycle_profile(now);
    hotkey_task(now);
    // Switch immediately, but only write Flash after 100 ms without controller
    // activity. The original chord bindings stay guarded across mapping changes.
    if(!boot_controls_idle || !input_ready)selection_save_at=now+100000;
    if(upr_selection_pending() && phase==MEASURE_IDLE && (int32_t)(now-selection_save_at)>=0) {
        uint32_t start=time_us_32();bool success=upr_save_selection();uint32_t elapsed=time_us_32()-start;
        if(elapsed>selection_save_max_us)selection_save_max_us=elapsed;
        if(!success) { selection_save_failures++;status_led_saved(false); }
    }
}
// Dedicated mouse-only route. Its short delivery sequence intentionally mirrors
// the combined route below, without gamepad events or per-report mode checks.
static void handle_mouse_only_input(const uc_event *e,bool mapped,ub_frame *frame) {
    int32_t x=0,y=0;
    bool relative=upr_mouse_delta(e,&x,&y);
    if(!input_ready || (!mapped && !relative))return;
    if(relative && !mapped)upr_tick(time_us_32(),ud_ready(),&frame->report);
    uint8_t buttons=um_route_buttons(active_output_options,&frame->report);
    memset(last_raw,0,sizeof(last_raw));memcpy(last_raw,e->data,e->length<4?e->length:4);
    if(mouse_output_ready()) {
        if(measuring() && (x || y || buttons!=mouse_queue.buttons))measurement.counts.input_changes++;
        record_mouse_buttons(mouse_queue.buttons,buttons,false,x||y);
        um_push(&mouse_queue,x,y,buttons,e->time_us,frame->sequence,true);
        if(in_window(e->time_us))ub_hist_add(&measurement.mapping,time_us_32()-e->time_us);
    } else { um_flush(&mouse_queue,buttons);upr_mouse_reset(); }
}
static bool discard_feedback(const uint8_t *data,uint16_t length,void *context) {
    (void)data;(void)length;(void)context;return true;
}
static void select_processing_path(void) {
    bool buttons=upr_low_speed();
    process_ack=buttons?process_button_ack:process_standard_ack;
    schedule_output=buttons?schedule_button_output:schedule_standard_output;
    input_tasks=buttons?button_input_tasks:standard_input_tasks;
    handle_input=buttons?handle_button_input:handle_standard_input;
    receive_feedback=buttons?discard_feedback:xfo_receive;
}
static void handle_standard_input(const uc_event *e) {
        ub_frame frame={.received_us=e->time_us,.sequence=++input_sequence};
        raw_reports++;
        if(measuring())measurement.counts.raw_reports++;
        if(!e->length || e->length>64) {
            if(input_ready && measuring())measurement.counts.bad_reports++;
            return;
        }
        bool mapped=upr_apply(e,time_us_32(),ud_ready(),&frame.report);
        if(mouse_mode() && !combined_mode()) {
            handle_mouse_only_input(e,mapped,&frame);return;
        }
        int32_t x=0,y=0;um_key_events keys={0};
        bool keys_ready=ud_ready() && !output_disconnected;
        bool relative=upr_pointing_input(e,keys_ready,&x,&y,&keys);
        frame.hold_directions=upr_hold_directions(e->time_us);
        if(relative && !mapped)upr_tick(time_us_32(),ud_ready(),&frame.report);
        if(mouse_mode()) {
            if(!input_ready || (!mapped && !relative))return;
            // A different report may carry buttons only. Decode failure must
            // never reuse the preceding report's relative movement.
            if(!relative)x=y=0;
            uint8_t buttons=um_route_buttons(active_output_options,&frame.report);
            memset(last_raw,0,sizeof(last_raw));memcpy(last_raw,e->data,e->length<4?e->length:4);
            if(mouse_output_ready()) {
                if(measuring()) {
                    measurement.dual.mouse_buttons_seen|=buttons;
                    if(x || y || buttons!=mouse_queue.buttons)measurement.dual.mouse_changes++;
                }
                record_mouse_buttons(mouse_queue.buttons,buttons,false,x||y);
                um_push(&mouse_queue,x,y,buttons,e->time_us,frame.sequence,true);
            } else { um_flush(&mouse_queue,buttons);upr_mouse_reset(); }
        }
        if(!mapped && !relative) {
            if(input_ready && measuring())measurement.counts.bad_reports++;
            return;
        }
        memset(last_raw,0,sizeof(last_raw));memcpy(last_raw,e->data,e->length<4?e->length:4);
        if(in_window(frame.received_us))ub_hist_add(&measurement.mapping,time_us_32()-frame.received_us);
        bool changed=!outgoing.have_latest || memcmp(&outgoing.latest.report,&frame.report,sizeof(frame.report)) || outgoing.latest.hold_directions!=frame.hold_directions;
        if(combined_mode()&&measuring())measurement.dual.pad_seen|=frame.report.buttons0|((uint32_t)frame.report.buttons1<<8);
        if(changed && measuring())measurement.counts.input_changes++;
        if(active_gyro_axes)ub_queue_push_gyro(&outgoing,&frame,active_gyro_axes);else ub_queue_push(&outgoing,&frame);
        for(unsigned i=0;i<keys.count;++i) {
            direction_generated++;
            if(ub_direction_blocked(&frame.report,keys.direction[i],udk_source_targets(upr_direction_settings(),keys.source[i])))direction_blocked++;
            else if(ub_direction_offer(&direction_pulse,keys.direction[i],keys.source[i],e->time_us))direction_enqueued++;
            else direction_dropped++;
        }
}
static void handle_button_input(const uc_event *e) {
    ub_frame frame={.received_us=e->time_us,.sequence=++input_sequence};
    ++raw_reports;if(measuring())++measurement.counts.raw_reports;
    if(!e->length || e->length>8) {
        if(input_ready && measuring())++measurement.counts.bad_reports;
        return;
    }
    if(!upr_apply_buttons(e,time_us_32(),ud_ready(),&frame.report))return;
    memset(last_raw,0,sizeof(last_raw));memcpy(last_raw,e->data,e->length<4?e->length:4);
    // A preceding mouse profile can still be disconnecting. Its wire format
    // must never receive a gamepad packet while the new output is prepared.
    if(mouse_mode())return;
    if(in_window(e->time_us))ub_hist_add(&measurement.mapping,time_us_32()-e->time_us);
    if(measuring() && (!outgoing.have_latest || memcmp(&outgoing.latest.report,&frame.report,sizeof(frame.report))))++measurement.counts.input_changes;
    ub_queue_push(&outgoing,&frame);
}
static void handle_host_event(const uc_event *e) {
    if(e->type==UC_INPUT) { handle_input(e);return; }
    if(active_host_mode==UH_XINPUT && e->type==UC_STATUS && (e->code==UC_DEVICE_FOUND || e->code==UC_DISCONNECTED))feedback_stop();
    if(active_host_mode==UH_SWITCH_PRO && e->type==UC_STATUS && (e->code==UC_DEVICE_FOUND || e->code==UC_DISCONNECTED)) {
        pro_input_changed=true;spo_stop();
    }
    if(e->type!=UC_INPUT && upr_event(e)) { config.input_interval_ms=upr_input_interval();reset_output(e->time_us); }
    if(e->type==UC_STATUS && (e->code==UC_INPUT_SPEED || e->code==UC_PROBING || e->code==UC_DISCONNECTED))
        select_processing_path();
    input_ready=upr_ready();
    if(e->type==UC_STATUS && e->code==UC_CONFIGURED && input_ready)request_profile_output(time_us_32());
    if(e->type==UC_STATUS) {
        if(e->code==UC_DISCONNECTED) {
            if(measuring())measurement.counts.input_disconnects++;
        }
    } else if(e->type==UC_STATISTICS) {
        memcpy(&host_stats,e->data,sizeof(host_stats));
        if(phase==MEASURE_STARTING && !start_request_pending && input_ready && ud_ready())begin_measurement(e->time_us);
        else if(phase==MEASURE_STOPPING)end_measurement(e->time_us);
    }
}
static void put32(uint8_t *data,uint32_t value) { memcpy(data,&value,4); }
static uint32_t get32(const uint8_t *data) { uint32_t value; memcpy(&value,data,4); return value; }
static bool configuration_valid(const ub_configuration *c) {
    if(c->version!=UB_VERSION || !c->output_interval_ms || c->axis_mode>2 || (c->output_options&~UM_OPTIONS_MASK) ||
       ((c->output_options&UM_COMBINED)&&!(c->output_options&UM_MOUSE)) ||
       ((c->output_options&UM_GAMEPAD_BUTTONS)&&((c->output_options&(UM_MOUSE|UM_COMBINED))!=(UM_MOUSE|UM_COMBINED))) ||
       c->boot_capture_ms>300000 || c->warmup_ms>30000)return false;
    for(unsigned i=0;i<12;++i)if(c->button_map[i]&0xc000)return false;
    return true;
}
static void publish_response(const uint8_t *reply) {
    uint32_t irq=save_and_disable_interrupts(); memcpy(response,reply,64);response_revision++;restore_interrupts(irq);
}
static void handle_command(void) {
    if(!atomic_load_explicit(&command_pending,memory_order_acquire))return;
    uint8_t local[64],reply[64]={'U','C','2','R',1};
    memcpy(local,command,64); atomic_store_explicit(&command_pending,false,memory_order_release);
    reply[5]=local[5]; reply[6]=local[6];
    uint8_t *payload=reply+8; const uint8_t *arg=local+8;
    if(measuring())measurement.counts.diagnostic_commands++;
    switch(local[5]) {
    case CMD_FIRMWARE:
        _Static_assert(sizeof(CONTROLLER_FIRMWARE_VERSION)<=24,"Firmware version must fit the USB response");
        memcpy(payload,"CBV1",4); payload[4]=1; payload[5]=1; // schema 1, RP2350-USB-A
        memcpy(payload+8,CONTROLLER_FIRMWARE_VERSION,sizeof(CONTROLLER_FIRMWARE_VERSION));
        memcpy(payload+32,"ControllerBridge",17);
        break;
    case CMD_INFO: {
        ud_statistics ds; ud_statistics_get(&ds);
        uint32_t flags=(ds.configured?1:0)|(input_ready?2:0)|(phase==MEASURE_RUNNING?4:0)|
            (saved_valid?8:0)|(phase==MEASURE_STARTING?16:0)|(config.boot_capture_ms?32:0)|(measurement_valid?64:0)|
            (phase==MEASURE_STOPPING?128:0);
        put32(payload,UB_VERSION); put32(payload+4,time_us_32()); put32(payload+8,flags);
        put32(payload+12,raw_reports); put32(payload+16,ds.acks); put32(payload+20,host_stats.in_naks);
        put32(payload+24,host_stats.transfer_errors); memcpy(payload+28,last_raw,4);
        if(outgoing.have_latest)memcpy(payload+32,&outgoing.latest.report,8);
        if(mouse_mode()&&!combined_mode()) { memset(payload+32,0,8);memcpy(payload+32,last_mouse_output,sizeof(last_mouse_output)); }
        payload[40]=config.input_interval_ms; payload[41]=config.output_interval_ms; payload[42]=config.axis_mode;
        payload[43]=active_output_options;
        put32(payload+44,upr_field_count()); put32(payload+48,ub_queue_depth(&outgoing));
        put32(payload+52,active_output_interval); break;
    }
    case CMD_GET_CONFIG:
        memcpy(payload,&config,sizeof(config));
        memcpy(payload+40,"DKC1",4);put32(payload+44,direction_settings.threshold);
        memcpy(payload+48,&direction_settings.trackball_gain10,4);
        payload[52]=2;payload[53]=direction_setting_saved;break;
    case CMD_SET_CONFIG: {
        ub_configuration c; memcpy(&c,arg,sizeof(c));
        if(phase!=MEASURE_IDLE) { reply[7]=2; break; }
        if(!configuration_valid(&c)) { reply[7]=1; break; }
        // Button assignments and output mode belong to the profile registry. Avoid
        // silently accepting obsolete CLI edits that would have no effect.
        if(c.axis_mode!=config.axis_mode || c.output_options!=config.output_options || memcmp(c.button_map,config.button_map,sizeof(c.button_map))) { reply[7]=5;break; }
        config=c; uc_request_poll_interval(config.input_interval_ms); break;
    }
    case CMD_SAVE_CONFIG:
        if(phase!=MEASURE_IDLE)reply[7]=2;
        else {
            if(!(direction_setting_saved=ub_store_save_configuration(&config,&direction_settings,true)))reply[7]=3;
            status_led_saved(reply[7]==0);
        }
        break;
    case CMD_START: {
        uint32_t duration=get32(arg);
        if(phase!=MEASURE_IDLE || output_change_requested) { reply[7]=2; break; }
        if(duration<1000 || duration>300000) { reply[7]=1; break; }
        duration_us=duration*1000; auto_save=arg[4]!=0; phase=MEASURE_STARTING;
        start_not_before=time_us_32()+20000; start_request_pending=true; break;
    }
    case CMD_STOP:
        if(phase==MEASURE_RUNNING) { phase=MEASURE_STOPPING; uc_request_statistics(); }
        else if(phase==MEASURE_STARTING)phase=MEASURE_IDLE;
        break;
    case CMD_SELECT_SNAPSHOT:
        if(arg[0])selected_valid=load_snapshot(&selected_snapshot);
        else if(measurement_valid) { selected_snapshot=measurement; selected_valid=true; }
        else selected_valid=false;
        if(!selected_valid)reply[7]=3;
        else { put32(payload,selected_snapshot.bytes); put32(payload+4,selected_snapshot.version); }
        break;
    case CMD_READ_SNAPSHOT: {
        uint32_t offset=get32(arg);
        if(!selected_valid || offset>=selected_snapshot.bytes) { reply[7]=1; break; }
        uint32_t n=selected_snapshot.bytes-offset; if(n>56)n=56;
        memcpy(payload,(const uint8_t *)&selected_snapshot+offset,n); break;
    }
    case CMD_ARM_BOOT: {
        uint32_t duration=get32(arg);
        if(phase!=MEASURE_IDLE) { reply[7]=2; break; }
        if(duration<1000 || duration>300000) { reply[7]=1; break; }
        config.boot_capture_ms=duration;
        if(!(direction_setting_saved=ub_store_save_configuration(&config,&direction_settings,true)))reply[7]=3;
        break;
    }
    case CMD_BOOTSEL: case CMD_REBOOT:
        feedback_stop();
        reboot_at=time_us_32()+250000; reboot_to_bootsel=local[5]==CMD_BOOTSEL; break;
    case CMD_LED:
        if(phase!=MEASURE_IDLE && arg[0])reply[7]=2;
        else if(!status_led_command(arg,payload))reply[7]=1;
        break;
    case CMD_BUTTON: {
        uc_bootsel_statistics bs;uc_bootsel_statistics_get(&bs);
        memcpy(payload,"BTN1",4);memcpy(payload+4,&bs,sizeof(bs));
        put32(payload+32,profile_switches);put32(payload+36,selection_save_failures);put32(payload+40,selection_save_max_us);
        put32(payload+44,(boot_button.idle_tracking?1u:0)|(boot_button.stable?2u:0)|(boot_button.need_release?4u:0));
        put32(payload+48,PB_HOLD_US/1000);put32(payload+52,50);break;
    }
    case CMD_DIRECTION_KEYS: {
        int32_t sums[3];upr_direction_accumulators(sums);
        memcpy(payload,"DKY1",4);payload[4]=1;payload[5]=upr_direction_enabled();
        put32(payload+8,upr_direction_threshold());memcpy(payload+12,sums,sizeof(sums));
        put32(payload+24,direction_generated);put32(payload+28,direction_enqueued);
        put32(payload+32,direction_pressed);put32(payload+36,direction_released);
        put32(payload+40,direction_dropped);put32(payload+44,direction_blocked);
        put32(payload+48,ub_queue_depth(&outgoing)+ub_direction_pending_frames(&direction_pulse));put32(payload+52,outgoing.drops);break;
    }
    case CMD_DIRECTION_SETTINGS:
    case CMD_SAVE_DIRECTION_SETTINGS: {
        if(local[5]==CMD_SAVE_DIRECTION_SETTINGS) {
            if(phase!=MEASURE_IDLE || output_change_requested) { reply[7]=2;break; }
            udk_settings next=direction_settings;
            uint8_t error=udk_settings_request(&direction_settings,arg,56,&next);
            if(error) { reply[7]=error;break; }
            bool unchanged=udk_settings_equal(&next,&direction_settings);
            if(!unchanged || !direction_setting_saved) {
                bool brightness_changed=next.led_brightness!=direction_settings.led_brightness;
                direction_setting_saved=ub_store_save_configuration(&config,&next,true);
                if(!direction_setting_saved) { status_led_saved(false);reply[7]=3;break; }
                direction_settings=next;upr_set_direction_settings(&direction_settings);
                status_led_set_brightness(direction_settings.led_brightness);
                if(!brightness_changed)status_led_saved(true);
                oled_work=status_oled_configure(direction_settings.display_type,direction_settings.display_rotate!=0);
                // Cancel only generated directions; ordinary buttons and the
                // pointer queue remain independent of this common-setting edit.
                ub_direction_reset(&direction_pulse);ub_queue_clear_hold(&outgoing);
            }
        }
        memcpy(payload,"UDSF",4);put32(payload+4,15);
        put32(payload+8,direction_settings.threshold);put32(payload+12,direction_settings.hold_ms);
        put32(payload+16,direction_settings.wait_ms);put32(payload+20,(direction_setting_saved?1u:0u)|((uint32_t)direction_settings.led_brightness<<1)|((uint32_t)direction_settings.display_rotate<<3));
        memcpy(payload+24,direction_settings.targets,4);memcpy(payload+28,direction_settings.paddle_targets,4);put32(payload+32,udk_modes_pack(&direction_settings));put32(payload+36,direction_settings.host_mode);
        put32(payload+40,udk_inertia_pack(&direction_settings));put32(payload+44,direction_settings.inertia_interval_ms);put32(payload+48,direction_settings.display_type);
        put32(payload+52,UDISPLAY_SUPPORTED_MASK);break;
    }
    case CMD_DIRECTION_TIMING:
        memcpy(payload,"DPT1",4);payload[4]=1;payload[5]=direction_pulse.phase;
        payload[6]=direction_pulse.level;payload[7]=direction_pulse.count;
        put32(payload+8,direction_settings.hold_ms*1000u);put32(payload+12,direction_settings.wait_ms*1000u);put32(payload+16,UB_DIRECTION_PENDING);
        put32(payload+20,direction_pulse.press_samples);put32(payload+24,direction_pulse.press_min);put32(payload+28,direction_pulse.press_max);
        put32(payload+32,direction_pulse.gap_samples);put32(payload+36,direction_pulse.gap_min);put32(payload+40,direction_pulse.gap_max);
        put32(payload+44,ub_direction_pending_frames(&direction_pulse));put32(payload+48,direction_pulse.phase_at);put32(payload+52,direction_pulse.source_us);break;
    case CMD_MOUSE:
        memcpy(payload,"MSE1",4);payload[4]=active_output_options;payload[5]=upr_output_options();
        payload[6]=upr_mouse_ready();payload[7]=mouse_queue.buttons;
        put32(payload+8,mouse_queue.inputs);put32(payload+12,mouse_queue.movement_inputs);
        put32(payload+16,mouse_queue.movement_acks);put32(payload+20,mouse_queue.button_acks);
        put32(payload+24,mouse_queue.drops);put32(payload+28,mouse_queue.max_depth);
        put32(payload+32,mouse_queue.input_x);put32(payload+36,mouse_queue.input_y);
        put32(payload+40,mouse_queue.acked_x);put32(payload+44,mouse_queue.acked_y);
        put32(payload+48,mouse_queue.pending_sources);put32(payload+52,mouse_queue.flushes);break;
    case CMD_HOST_OUTPUT:
        memcpy(payload,"HOS1",4);payload[4]=direction_settings.host_mode;payload[5]=active_host_mode;
        payload[6]=host_output.state;payload[7]=!mouse_mode() || combined_mode();
        put32(payload+8,UH_PROBE_US/1000u);break;
    case CMD_RUMBLE:
        spo_status(payload);put32(payload+16,upr_bank_generation());break;
    case CMD_CALIBRATION_QUIET: {
        bool valid=arg[0]<=2 && !arg[1] && !arg[2] && !arg[3];
        for(unsigned i=20;i<56;++i)if(arg[i])valid=false;
        if(!valid || !ucf_calibration_command(arg[0],get32(arg+4),get32(arg+8),get32(arg+12),get32(arg+16),upr_bank_generation()))reply[7]=4;
        spo_status(payload);put32(payload+16,upr_bank_generation());break;
    }
    case CMD_MOUSE_WIRE:
        memcpy(payload,"MWR1",4);payload[4]=ud_mouse_protocol(combined_mode());payload[5]=UM_REPORT_BYTES;
        payload[6]=mouse_mode();payload[7]=combined_mode();
        put32(payload+8,payload[4]?32767:127);break;
    case CMD_APPLY_OUTPUT:
        if(phase!=MEASURE_IDLE) { reply[7]=2;break; }
        if(get32(arg)!=upr_bank_generation() || arg[4]!=upr_active_slot()) { reply[7]=4;break; }
        // The GUI first reads back the committed profile/bank, then applies
        // its USB layout. A layout change cannot interrupt that verification.
        payload[6]=request_profile_output(time_us_32());
        memcpy(payload,"OUT1",4);payload[4]=active_output_options;payload[5]=upr_output_options();
        break;
    default: {
        bool changed=false;
        if(!upr_command(local[5],arg,payload,&reply[7],phase!=MEASURE_IDLE,&changed))reply[7]=1;
        if(local[5]==20 && !reply[7])put32(payload+44,get32(payload+44)|32u|128u|256u|1024u);
        if(changed) {
            feedback_stop();
            config.input_interval_ms=upr_input_interval();input_ready=upr_ready();reset_output(time_us_32());
            switch_inputs=upr_switch_inputs();boot_controls_idle=switch_inputs==0 && upr_switch_released();
            hotkey=(profile_hotkey){.previous=switch_inputs&upr_switch_keys(),.initialized=true};
        }
        if(changed && (local[5]==UPR_CMD_SELECT_PROFILE || (local[5]==26 && upr_group_count()>1)))status_led_profile(upr_profile_number());
        else if(local[5]==26 && (reply[7]==0 || reply[7]==3))status_led_saved(reply[7]==0);
        break;
    }
    }
    publish_response(reply);
}
static void start_usb_output(uint8_t options) {
    uh_select(&host_output,effective_host_selection(options));
    active_output_options=options;active_host_mode=host_output.active;
    pro_reply_flight=pro_input_changed=false;active_pro_profile_crc=pro_current_crc=upr_profile_crc();active_gyro_axes=upr_gyro_axes();
    ucf_calibration_cancel();
    if(active_host_mode==UH_GAMECUBE) { gco_init();ucf_select(false); }
    else if(active_host_mode==UH_SWITCH_PRO)spo_init();
    else if(active_host_mode==UH_XINPUT)xfo_init();
    else ucf_select(false);
    xinput_clock=(xw_clock){.requested_interval=upr_input_interval(),
        .responsive=active_gyro_axes || (upr_rumble_enabled() && !mouse_mode())};
    configuration_portal=(xw_portal){0};
    memcpy(configuration_portal.device_id,configuration_device_id.id,sizeof(configuration_portal.device_id));
    atomic_store_explicit(&xinput_accepted,false,memory_order_release);
    flight_valid=mouse_flight_valid=mouse_was_ready=pad_was_ready=false;
    atomic_store_explicit(&ack_pending,false,memory_order_release);
    atomic_store_explicit(&mouse_ack_pending,false,memory_order_release);
    last_armed_sequence=last_mouse_armed_sequence=last_poll_ack=last_mouse_poll_ack=0;
    ub_queue_reset(&outgoing);
    um_init(&mouse_queue);upr_mouse_reset();
    sw_report initial;upr_output_report(time_us_32(),&initial);
    uint8_t initial_mouse[UM_REPORT_BYTES]={0};
    if(mouse_mode())initial_mouse[0]=um_route_buttons(active_output_options,&initial);
    if(combined_mode() && !(active_output_options&UM_GAMEPAD_BUTTONS))sw_navigation(&initial,&initial);
    memcpy(last_mouse_output,initial_mouse,sizeof(initial_mouse));
    um_flush(&mouse_queue,initial_mouse[0]);
    // The mouse queue already has its initial buttons; only gamepad output
    // needs an initial pad frame or direction-hold snapshot.
    if(!mouse_mode() || combined_mode()) {
        ub_frame current={.report=initial,.received_us=time_us_32(),.sequence=++input_sequence,.hold_directions=upr_hold_directions(time_us_32())};
        ub_queue_push(&outgoing,&current);
    }
    memcpy(output_configuration,combined_mode()?um_combined_configuration_descriptor:mouse_mode()?um_configuration_descriptor:sw_configuration_descriptor,
        mouse_mode()?sizeof(um_configuration_descriptor):sizeof(sw_configuration_descriptor));
    // Match the interrupt endpoint reservation to the actual 8-byte input.
    // Switch 2 polled this at 1 ms; the legacy 64-byte reservation gave 8 ms.
    // EP0 remains 64 bytes for descriptors and diagnostic Feature reports.
    output_configuration[31]=8;
    output_configuration[33]=active_output_interval=config.output_interval_ms;
    ud_options output={.device=sw_device_descriptor,.device_length=18,
        .configuration=output_configuration,.configuration_length=34,.report=sw_report_descriptor,.report_length=102,
        .manufacturer="BDA",.product="NSW wired controller",.input_length=8,.initial_input=(const uint8_t *)&initial,
        .get_feature=get_feature,.set_feature=set_feature,.complete=input_complete};
    if(combined_mode()) {
        output.configuration_length=sizeof(um_combined_configuration_descriptor);
        output.secondary_report=um_report_descriptor;output.secondary_report_length=sizeof(um_report_descriptor);
        output.secondary_input_length=sizeof(initial_mouse);output.secondary_initial_input=initial_mouse;
        output.secondary_relative_mouse=true;output.secondary_complete=mouse_complete;
        output_configuration[56]=8;
        output_configuration[58]=active_output_interval;
    } else if(mouse_mode()) {
        output.device=um_device_descriptor;output.report=um_report_descriptor;output.report_length=sizeof(um_report_descriptor);
        output.configuration_length=sizeof(um_configuration_descriptor);
        output.configuration_report=um_feature_descriptor;output.configuration_report_length=sizeof(um_feature_descriptor);
        output.manufacturer="ControllerBridge";output.product="ControllerBridge USB Mouse";
        output.input_length=sizeof(initial_mouse);output.initial_input=initial_mouse;output.relative_mouse=true;
    }
    if(active_host_mode==UH_SWITCH_PRO) {
        sp_descriptors(SP_PRO1,&output);
        memcpy(output_configuration,output.configuration,41);
        memcpy(output_configuration+41,um_configuration_descriptor+34,25);
        output_configuration[2]=66;output_configuration[4]=2;
        output_configuration[33]=active_output_interval=config.output_interval_ms;
        output.configuration=output_configuration;output.configuration_length=66;
        output.configuration_report=um_feature_descriptor;output.configuration_report_length=sizeof(um_feature_descriptor);
        output.configuration_interface=1;output.configuration_endpoint=2;
        output.try_output=spo_receive;output.bus_event=spo_bus_event;
        uint8_t initial_pro[64];sp_encode(SP_PRO1,&initial,initial_pro,time_us_32());output.initial_input=initial_pro;
        ud_init(&output);return;
    }
    if(active_host_mode==UH_GAMECUBE) {
        gc_descriptors(&output);
        memcpy(output_configuration,output.configuration,41);
        memcpy(output_configuration+41,um_configuration_descriptor+34,25);
        output_configuration[2]=66;output_configuration[4]=2;output_configuration[61]=0x83;
        output_configuration[33]=output_configuration[40]=active_output_interval=config.output_interval_ms?config.output_interval_ms:1;
        output.configuration=output_configuration;output.configuration_length=66;
        output.configuration_report=um_feature_descriptor;output.configuration_report_length=sizeof(um_feature_descriptor);
        output.configuration_interface=1;output.configuration_endpoint=3;
        output.try_output=gco_receive;output.bus_event=gco_bus_event;
        uint8_t initial_gc[GC_REPORT_BYTES];gc_encode(&initial,initial_gc);output.initial_input=initial_gc;
        ud_init(&output);return;
    }
    if(active_host_mode==UH_XINPUT && (!mouse_mode() || combined_mode())) {
        bool combined=combined_mode();
        memcpy(output_configuration,combined?xw_combined_configuration_descriptor:xw_configuration_descriptor,
            combined?XW_COMBINED_CONFIGURATION_BYTES:XW_CONFIGURATION_BYTES);
        output.device=combined?xw_combined_device_descriptor:xw_device_descriptor;
        output.configuration_length=combined?XW_COMBINED_CONFIGURATION_BYTES:XW_CONFIGURATION_BYTES;
        output.report=NULL;output.report_length=0;
        output.configuration_report=um_feature_descriptor;output.configuration_report_length=sizeof(um_feature_descriptor);
        output.configuration_interface=combined?5:4;output.configuration_endpoint=combined?6:5;
        if(!combined) { output.configuration_report=NULL;output.configuration_report_length=0; }
        output.secondary_interface=4;output.secondary_endpoint=5;
        output.output_endpoint=1;output.control_read=host_control_read;output.try_output=host_output_received;output.bus_event=xfo_bus_event;
        output.short_string_stall_mask=(1u<<1)|(1u<<3);
        output.manufacturer=NULL;output.product=NULL;output.serial=NULL; // Exact raw strings in xw_control_read.
        output.input_length=XW_REPORT_BYTES;
        active_output_interval=xw_poll_interval(xinput_clock.requested_interval);
        xw_set_poll_interval(output_configuration,xinput_clock.requested_interval);
        // ud_init copies the initial report before this local buffer expires.
        uint8_t initial_xinput[XW_REPORT_BYTES];xw_encode(&initial,initial_xinput);
        output.initial_input=initial_xinput;
        if(combined)output_configuration[177]=config.output_interval_ms;
        ud_init(&output);return;
    }
    ud_init(&output);
}
static void host_auto_task(uint32_t now) {
    if(!uh_pending(&host_output) || output_disconnected || output_change_requested ||
       (mouse_mode() && !combined_mode()))return;
    ud_statistics device;ud_statistics_get(&device);
    bool accepted=atomic_load_explicit(&xinput_accepted,memory_order_acquire);
    if(uh_poll(&host_output,now,device.resets || device.setups || device.sof,device.configured,accepted)) {
        output_change_requested=true;output_change_at=now;
    }
}
static void output_change_task(uint32_t now) {
    if(!output_change_requested || phase!=MEASURE_IDLE || (int32_t)(now-output_change_at)<0)return;
    if(!output_disconnected) {
        if(profile_output_matches()) {
            request_profile_output(now);return;
        }
        ud_disconnect();output_disconnected=true;output_change_at=now+250000;
        flight_valid=mouse_flight_valid=false;
        atomic_store_explicit(&ack_pending,false,memory_order_release);
        atomic_store_explicit(&mouse_ack_pending,false,memory_order_release);
    } else {
        // USB-A enumeration and the shortcut release guard keep running.
        // Build from the latest selected profile; never replay detached input.
        start_usb_output(upr_output_options());
        output_disconnected=output_change_requested=false;
    }
}
// Run dispatch from SRAM so UI/configuration code growth cannot evict this loop from XIP cache.
static void process_button_ack(void) {
    if(!atomic_exchange_explicit(&ack_pending,false,memory_order_acquire))return;
    if(pro_reply_flight && !ack_cookie) {
        if(active_host_mode==UH_GAMECUBE)gco_reply_complete(ack_success);else spo_reply_complete(ack_success);
        pro_reply_flight=false;return;
    }
    if(!flight_valid || flight.sequence!=ack_cookie)return;
    if(ack_success) {
        if(measuring()) {
            if(last_poll_ack)ub_hist_add(&measurement.poll_gap,ack_time-last_poll_ack);
            last_poll_ack=ack_time;
            if(flight.transition)++measurement.counts.transitions_acked;
            if(flight.sequence && flight.sequence!=last_ack_sequence && in_window(flight.received_us)) {
                ++measurement.counts.fresh_acked;ub_hist_add(&measurement.ack,ack_time-flight.received_us);
                if(flight.transition)ub_hist_add(&measurement.transition_ack,ack_time-flight.received_us);
            } else ++measurement.counts.repeat_acked;
        }
        last_ack_sequence=flight.sequence;
    }
    flight_valid=false;
}
static void schedule_button_output(void) {
    if(mouse_mode() || !ud_ready()) { pad_was_ready=false;return; }
    if(!pad_was_ready)xinput_clock.next_report=time_us_32();
    pad_was_ready=true;
    if(atomic_load_explicit(&ack_pending,memory_order_acquire))return;
    if(active_host_mode==UH_SWITCH_PRO) {
        if(pro_reply_flight)return;
        const uint8_t *reply=spo_reply();
        if(reply) {
            if(flight_valid) {
                if(flight.transition || !ud_cancel_repeat())return;
                flight_valid=false;
            }
            uint32_t armed;
            if(ud_send(reply,64,0,&armed)) { spo_reply_started();pro_reply_flight=true; }
            return;
        }
    }
    if(active_host_mode==UH_GAMECUBE) {
        if(pro_reply_flight)return;
        unsigned reply_length;const uint8_t *reply=gco_reply(&reply_length);
        if(reply || !gco_polling()) {
            if(flight_valid) { if(!ud_cancel_repeat())return;flight_valid=false; }
            uint32_t armed;
            if(reply && ud_send(reply,reply_length,0,&armed)) { gco_reply_started();pro_reply_flight=true; }
            return;
        }
    }
    if(active_host_mode==UH_XINPUT && !xw_report_due(&xinput_clock,time_us_32()))return;
    bool from_queue=ub_queue_depth(&outgoing)!=0;ub_frame next;
    if(from_queue)next=outgoing.pending[outgoing.read];
    else {
        if(outgoing.have_latest)next=outgoing.latest;
        else { memset(&next,0,sizeof(next));sw_neutral(&next.report); }
        next.transition=false;
    }
    if(flight_valid) {
        if(!flight.transition && (from_queue || memcmp(&flight.report,&next.report,sizeof(next.report)))) {
            if(!ud_cancel_repeat())return;
            if(measuring())++measurement.counts.repeats_replaced;
            flight_valid=false;
        } else return;
    }
    flight=next;uint32_t armed;uint8_t encoded[64];
    const uint8_t *wire=(const uint8_t *)&flight.report;unsigned length=SW_REPORT_BYTES;
    if(active_host_mode==UH_XINPUT) { xw_encode(&flight.report,encoded);wire=encoded;length=XW_REPORT_BYTES; }
    else if(active_host_mode==UH_SWITCH_PRO) { spo_encode(&flight.report,encoded,time_us_32());wire=encoded;length=64; }
    else if(active_host_mode==UH_GAMECUBE) { gc_encode(&flight.report,encoded);wire=encoded;length=GC_REPORT_BYTES; }
    if(ud_send(wire,length,flight.sequence,&armed)) {
        flight_analog_epoch=0;memset(&flight_analog_plan,0,sizeof(flight_analog_plan));
        if(active_host_mode==UH_XINPUT)xw_report_sent(&xinput_clock,armed);
        if(from_queue) { ub_frame consumed;ub_queue_pop(&outgoing,&consumed); }
        flight_valid=true;
        if(flight.sequence && flight.sequence!=last_armed_sequence && in_window(flight.received_us)) {
            ub_hist_add(&measurement.ready,armed-flight.received_us);
            if(flight.transition)ub_hist_add(&measurement.transition_ready,armed-flight.received_us);
        }
        last_armed_sequence=flight.sequence;
    }
}
static void __not_in_flash_func(standard_input_tasks)(void) {
        // Repeat edges are generated even by HID devices that only report
        // physical changes. They use the same ordered transition queue as input.
        uint32_t rapid_now=time_us_32();sw_report rapid_report;
        if(upr_tick(rapid_now,ud_ready(),&rapid_report)) {
            ub_frame frame={.report=rapid_report,.received_us=rapid_now,.sequence=++input_sequence};
            if(measuring()&&!combined_mode())measurement.counts.input_changes++;
            if(mouse_mode()) {
                if(input_ready && mouse_output_ready()) {
                    uint8_t buttons=um_route_buttons(active_output_options,&frame.report);
                    if(combined_mode()&&measuring()&&buttons!=mouse_queue.buttons)measurement.dual.mouse_changes++;
                    record_mouse_buttons(mouse_queue.buttons,buttons,false,false);
                    um_push(&mouse_queue,0,0,buttons,rapid_now,frame.sequence,false);
                }
            }
            if(!mouse_mode()||combined_mode()) {
                frame.hold_directions=upr_hold_directions(rapid_now);
                if(combined_mode()) {
                    if(!(active_output_options&UM_GAMEPAD_BUTTONS))sw_navigation(&frame.report,&frame.report);
                    if(measuring()) {
                        measurement.dual.pad_seen|=frame.report.buttons0|((uint32_t)frame.report.buttons1<<8);
                        if(!outgoing.have_latest||memcmp(&outgoing.latest.report,&frame.report,sizeof(frame.report)))measurement.counts.input_changes++;
                    }
                }
                if(active_gyro_axes)ub_queue_push_gyro(&outgoing,&frame,active_gyro_axes);else ub_queue_push(&outgoing,&frame);
            }
        }
        if(ucf_calibration_pending())ucf_calibration_tick(time_us_32(),upr_bank_generation());
        if(active_host_mode==UH_SWITCH_PRO) {
            sw_report current;if(outgoing.have_latest)current=outgoing.latest.report;else sw_neutral(&current);
            spo_service(&current,upr_rumble_enabled() && input_ready && ud_ready() && !output_change_requested && !reboot_at &&
                !pro_input_changed && active_pro_profile_crc==pro_current_crc);
            ud_output_service();
        } else if(active_host_mode==UH_GAMECUBE) {
            gco_service();ud_output_service();
        } else if(active_host_mode==UH_XINPUT) {
            if(upr_rumble_enabled() || xfo_pending())xfo_service(upr_rumble_enabled() && !mouse_mode() &&
                input_ready && ud_ready() && !output_change_requested && !reboot_at);
            ud_output_service();
        }
}
static void __not_in_flash_func(button_input_tasks)(void) {
    uint32_t now=time_us_32();sw_report report;
    if(upr_tick(now,ud_ready(),&report) && !mouse_mode()) {
        ub_frame frame={.report=report,.received_us=now,.sequence=++input_sequence};
        if(measuring())++measurement.counts.input_changes;
        ub_queue_push(&outgoing,&frame);
    }
    // Pro output still owes its host protocol replies, with feedback disabled.
    if(active_host_mode==UH_SWITCH_PRO) {
        sw_report current;if(outgoing.have_latest)current=outgoing.latest.report;else sw_neutral(&current);
        spo_service(&current,false);ud_output_service();
    } else if(active_host_mode==UH_GAMECUBE) { gco_service();ud_output_service(); }
    else if(active_host_mode==UH_XINPUT)ud_output_service();
}
int __not_in_flash_func(main)(void) {
    set_sys_clock_khz(120000,true);
    pico_get_unique_board_id(&configuration_device_id);
    status_led_init();
    bool config_valid=ub_store_load(0,&config,sizeof(config)) && configuration_valid(&config);
    if(!config_valid)egret_default_configuration(&config);
    direction_setting_saved=config_valid && ub_store_load_direction_settings(&direction_settings);
    status_led_set_brightness(direction_settings.led_brightness);
    // Resolve old profile routing while its original common defaults are intact.
    // Commit the migrated bank before extending the single common-settings sector.
    upr_init(&direction_settings);
    upr_set_direction_settings(&direction_settings);
    boot_capture_ms=config.boot_capture_ms;
    // Add missing hidden records once; preserve each independently valid value.
    // Consume a boot capture in the same write.
    // Existing profiles, measurement data, and the legacy config prefix survive.
    if(boot_capture_ms || !direction_setting_saved) {
        config.boot_capture_ms=0;
        direction_setting_saved=ub_store_save_configuration(&config,&direction_settings,false);
        if(!direction_setting_saved)boot_capture_ms=0;
    }
    bool oled_present=status_oled_init(direction_settings.display_type,direction_settings.display_rotate!=0);
    oled_work=oled_present && direction_settings.display_type!=UDISPLAY_OFF;
    saved_valid=load_snapshot(&selected_snapshot);
    start_usb_output(0);
    uc_request_poll_interval(config.input_interval_ms);
    multicore_launch_core1(host_core);
    for(;;) {
        process_ack();
        uc_event e;
        while(next_event(&e)) {
            handle_host_event(&e); process_ack(); schedule_output();
            // Learning/GUI observation is not on the input-to-output-ready path.
            // Retain every source state, but only after the mapped packet is armed.
            if(e.type==UC_INPUT) {
                upr_event(&e);
                // Cache only after output is armed; never scan controls in the idle loop.
                switch_inputs=upr_switch_inputs();boot_controls_idle=switch_inputs==0 && upr_switch_released();
                // Use source reception time, so a backlog cannot compress
                // physically separated edges into the 100 ms chord window.
                hotkey_task(e.time_us);
            } else if(!input_ready)boot_controls_idle=false;
            status_led_event(&e);
        }
        input_tasks();
        schedule_output(); handle_command();
        uint32_t now=time_us_32();
        boot_button_task(now);
        now=time_us_32();
        if(!reboot_at) { host_auto_task(now);output_change_task(now); }
        status_led_task(now,input_ready,ud_ready(),upr_led_rgb());
        if(oled_work)oled_work=status_oled_task(now,active_host_mode==UH_XINPUT?'X':active_host_mode==UH_GAMECUBE?'G':'S',
            upr_active_slot(),upr_bank_generation(),upr_profile_name());
        if(boot_capture_ms && input_ready && ud_ready() && !output_change_requested) {
            if(!ready_since)ready_since=now;
            if((uint32_t)(now-ready_since)>=config.warmup_ms*1000) {
                duration_us=boot_capture_ms*1000; boot_capture_ms=0; auto_save=true;
                phase=MEASURE_STARTING; start_not_before=now+20000; start_request_pending=true;
            }
        } else if(!input_ready || !ud_ready() || output_change_requested)ready_since=0;
        if(phase==MEASURE_STARTING && start_request_pending && input_ready && ud_ready() &&
           (int32_t)(now-start_not_before)>=0) {
            start_request_pending=false; uc_request_statistics();
        }
        if(phase==MEASURE_RUNNING && (uint32_t)(now-measurement.start_us)>=duration_us) {
            phase=MEASURE_STOPPING; uc_request_statistics();
        }
        if(save_pending) {
            save_pending=false;
            saved_valid=ub_store_save(1,&measurement,sizeof(measurement),true);
            if(!saved_valid)measurement.counts.save_failures++;
        }
        if(reboot_at && (int32_t)(now-reboot_at)>=0) {
            ud_disconnect();
            if(reboot_to_bootsel)reset_usb_boot(0,0); else watchdog_reboot(0,0,10);
            for(;;)tight_loop_contents();
        }
        tight_loop_contents();
    }
}

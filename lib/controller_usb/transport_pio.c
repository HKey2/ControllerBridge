#include "transport.h"
#include "controller_usb.h"
#include <stdatomic.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/sync.h"
#include "pio_usb.h"
#include "pio_usb_ll.h"
#include <string.h>

static ut_result completed[PIO_USB_EP_POOL_CNT];
static uint16_t lengths[PIO_USB_EP_POOL_CNT];
static uint32_t next_frame,feedback_frame;
uint8_t uc_feedback_endpoint;
extern void uc_pio_feedback_frame(void);
extern bool uc_pio_feedback_slice(uint8_t endpoint);
static ut_metrics metrics;
static bool sense_speed;
static uint32_t received_us[PIO_USB_EP_POOL_CNT];
static uint8_t receive_slot[16];

static atomic_bool display_enabled;
static uint8_t display_endpoint;
static uint32_t display_polls,display_bytes,display_generation,display_reports;
static atomic_uint display_sequence,display_words[7];
void uc_display_enable(bool enabled) { atomic_store_explicit(&display_enabled,enabled,memory_order_relaxed); }
void ut_display_select(uint8_t endpoint) { display_endpoint=endpoint;++display_generation; }
void ut_display_invalidate(void) { ++display_generation; }
void ut_display_publish(bool connected,uint32_t interval_ms) {
    if(!atomic_load_explicit(&display_enabled,memory_order_relaxed))return;
    uint32_t values[]={time_us_32(),display_polls,display_bytes,display_generation,connected,display_reports,connected?interval_ms:0};
    // Atomic words avoid C data races; an odd/changed sequence rejects a torn
    // snapshot. No spinning or waiting on either USB core.
    atomic_fetch_add(&display_sequence,1);
    for(unsigned i=0;i<7;++i)atomic_store(&display_words[i],values[i]);
    atomic_fetch_add(&display_sequence,1);
}
bool uc_display_get(uc_display_metrics *out) {
    unsigned sequence=atomic_load(&display_sequence);if(!sequence || (sequence&1))return false;
    uint32_t words[7];for(unsigned i=0;i<7;++i)words[i]=atomic_load(&display_words[i]);
    if(sequence!=atomic_load(&display_sequence))return false;
    _Static_assert(sizeof(*out)==sizeof(words),"display snapshot size");
    memcpy(out,words,sizeof(words));return true;
}

// Called after RX/ACK finishes. The receive timestamp feeds normal input timing;
// bus-response counters also provide the device's operational status.
void __not_in_flash_func(uc_pio_input_complete)(uint8_t address, uint8_t endpoint,
                                       uint8_t pid, int length, uint8_t expected) {
    if (!(endpoint & 127) || address != 1) return;
    uint32_t now = time_us_32();
    metrics.in_tokens++;
    if(atomic_load_explicit(&display_enabled,memory_order_relaxed)) {
        if(endpoint==display_endpoint)++display_polls;
        if(length>=0 && pid==expected) {
            display_bytes+=(uint32_t)length;
            if(length && endpoint==display_endpoint)++display_reports;
        }
    }
    if (pid == USB_PID_NAK && length < 0) metrics.in_naks++;
    else if (length >= 0 && pid != expected) metrics.in_duplicates++;
    else if (length < 0) metrics.in_packet_errors++;
    if (length >= 0 && pid == expected) {
        unsigned slot=receive_slot[endpoint&15u];
        if(slot)received_us[slot-1]=now;
    }
}

static int find_ep(uint8_t address, uint8_t endpoint) {
    for (unsigned i = 0; i < PIO_USB_EP_POOL_CNT; ++i) {
        endpoint_t *ep = PIO_USB_ENDPOINT(i);
        if (ep->size && ep->dev_addr == address && ep->root_idx == 0 &&
            (ep->ep_num == endpoint || (!(endpoint & 127) && !(ep->ep_num & 127))))
            return (int)i;
    }
    return -1;
}

// Override the optional legacy upper stack: no TinyUSB host, no automatic
// descriptor interpretation, and no application callbacks in the packet path.
void __not_in_flash_func(pio_usb_host_irq_handler)(uint8_t root_index) {
    root_port_t *root = PIO_USB_ROOT_PORT(root_index);
    uint32_t success = root->ep_complete, error = root->ep_error, stall = root->ep_stalled;
    for (unsigned i = 0; i < PIO_USB_EP_POOL_CNT; ++i) {
        uint32_t mask = 1u << i;
        if ((success | error | stall) & mask) {
            lengths[i] = PIO_USB_ENDPOINT(i)->actual_len;
            completed[i] = (stall & mask) ? UT_STALL : (error & mask) ? UT_ERROR : UT_OK;
        }
    }
    // Resolve electrical detach once at the notification. A fixed D+ pull-up
    // can mask it; transfer errors still return that connection to discovery.
    if(sense_speed && (root->ints&PIO_USB_INTS_DISCONNECT_BITS))
        for(unsigned i=0;i<PIO_USB_EP_POOL_CNT;++i)completed[i]=UT_DISCONNECTED;
    root->ep_complete = root->ep_error = root->ep_stalled = root->ep_continue = 0;
    root->ints = 0;
}

void ut_init(uint8_t dp_pin,bool detect_speed) {
    sense_speed=detect_speed;
    // This core owns the PIO engine. Core 0 owns native USB/CDC interrupts.
    save_and_disable_interrupts();
    pio_usb_configuration_t cfg = PIO_USB_DEFAULT_CONFIG;
    cfg.pin_dp = dp_pin;
    cfg.pio_tx_num = 1;
    cfg.pio_rx_num = 1;
    cfg.skip_alarm_pool = true;
    pio_usb_host_init(&cfg);
    root_port_t *root = PIO_USB_ROOT_PORT(0);
    // Line-state detection does not identify the resistor configuration.
    // R13 may hold D+ high with no device; EP0 replies establish a connection.
    root->connected = !sense_speed;
    root->is_fullspeed = true;
    root->suspended = true;
    next_frame = time_us_32() + 1000;
    ut_wait_for_device(750);
}

void __not_in_flash_func(ut_pump)(void) {
    uint32_t now = time_us_32();
    if ((int32_t)(now - next_frame) < 0) return;
    uint32_t delay = now - next_frame;
    if (delay > 50) metrics.late_frames++;
    next_frame += 1000;
    // Never burst several frames to catch up after enumeration/log work.
    if (delay >= 1000) next_frame = now + 1000;
    if(uc_feedback_endpoint)uc_pio_feedback_frame();else pio_usb_host_frame();
    uint32_t elapsed = time_us_32() - now;
    if (elapsed > metrics.max_frame_us) metrics.max_frame_us = elapsed;
}

extern void uc_pio_flash_prepare(void);
extern void uc_pio_flash_frame(void);
void ut_flash_prepare(void) { uc_pio_flash_prepare(); }
void __not_in_flash_func(ut_flash_pump)(void) {
    uint32_t now=time_us_32();
    if((int32_t)(now-next_frame)<0)return;
    uint32_t delay=now-next_frame;
    next_frame+=1000;
    if(delay>=1000)next_frame=now+1000;
    uc_pio_flash_frame();
}
void ut_flash_resume(void) {
    // Give queued endpoints a real frame between Flash operations. Merely
    // returning to the host loop can miss every frame during page programming.
    while((int32_t)(time_us_32()-next_frame)<0)tight_loop_contents();
    ut_pump();
}

void ut_delay_ms(uint32_t ms) {
    uint32_t start = time_us_32();
    while ((uint32_t)(time_us_32() - start) < ms * 1000) ut_pump();
}
uint32_t __not_in_flash_func(ut_idle_budget_us)(void) {
    int32_t remaining=(int32_t)(next_frame-time_us_32());
    return remaining>0?(uint32_t)remaining:0;
}

void ut_close_device(uint8_t address) { if(address==1) { ut_display_select(0);memset(receive_slot,0,sizeof(receive_slot)); }pio_usb_host_close_device(0, address); }
void ut_wait_for_device(uint32_t ms) {
    ut_close_device(0);ut_close_device(1);
    // Leave the bus at idle without SOFs or probes so a newly attached
    // controller can complete startup. Do not hold it in USB reset here.
    PIO_USB_ROOT_PORT(0)->suspended = true;
    ut_delay_ms(ms);
}
// Only used before a bus reset, with the bus suspended and endpoints closed.
// A2 input leakage can hold a released line high on the unmodified board;
// the packet-path reader's short drain may not clear it during attachment.
static port_pin_status_t attachment_idle(root_port_t *root) {
    port_pin_status_t idle=pio_usb_bus_get_line_state(root);
#if defined(PICO_RP2350) && PICO_RP2350
    if(idle==PORT_PIN_SE1) {
        uint32_t chip=*((io_ro_32*)(SYSINFO_BASE+SYSINFO_CHIP_ID_OFFSET));
        uint32_t revision=(chip&SYSINFO_CHIP_ID_REVISION_BITS)>>SYSINFO_CHIP_ID_REVISION_LSB;
        if(revision<=2) {
            hw_clear_bits(&pads_bank0_hw->io[root->pin_dp],PADS_BANK0_GPIO0_IE_BITS);
            hw_clear_bits(&pads_bank0_hw->io[root->pin_dm],PADS_BANK0_GPIO0_IE_BITS);
            busy_wait_us(100);
            // The existing reader re-enables both inputs before sampling.
            idle=pio_usb_bus_get_line_state(root);
        }
    }
#endif
    return idle;
}
bool ut_reset(bool low_speed_fallback) {
    ut_close_device(0);
    ut_close_device(1);
    memset(completed, 0, sizeof(completed));
    root_port_t *root = PIO_USB_ROOT_PORT(0);
    root->suspended=true;
    if(low_speed_fallback) {
        if(!sense_speed || attachment_idle(root)!=PORT_PIN_LS_IDLE) {
            root->connected=false;return false;
        }
        ut_delay_ms(2);
        if(attachment_idle(root)!=PORT_PIN_LS_IDLE) {
            root->connected=false;return false;
        }
    }
    // The primary R13-fitted/Full Speed path must reach reset even if A2
    // leakage leaves SE1 at idle. Driving SE0 also clears that leakage.
    // Only descriptor replies, not these idle levels, establish a device.
    root->is_fullspeed=!low_speed_fallback;
    root->connected=true;
    pio_usb_host_port_reset_start(0);
    ut_delay_ms(30);
    pio_usb_host_port_reset_end(0);
    ut_delay_ms(10);
    return !sense_speed || root->connected;
}

// Only used during failed Elite 2 enumeration, never during active input.
// USB 2.0 7.1.7.7: >=20 ms K, low-speed EOP, 10 ms recovery with SOF only.
void ut_resume_fullspeed(void) {
    ut_close_device(0);ut_close_device(1);
    root_port_t *root=PIO_USB_ROOT_PORT(0);
    pio_port_t *pp=PIO_USB_PIO_PORT(0);
    root->suspended=true;
    ut_delay_ms(10);
    gpio_set_outover(root->pin_dp,GPIO_OVERRIDE_LOW);
    gpio_set_outover(root->pin_dm,GPIO_OVERRIDE_HIGH);
    gpio_set_oeover(root->pin_dp,GPIO_OVERRIDE_HIGH);
    gpio_set_oeover(root->pin_dm,GPIO_OVERRIDE_HIGH);
    ut_delay_ms(20);
    // Borrow the idle TX state machine for an exact 8+4 cycles at 6 MHz.
    // Restore its four instructions before SOF or any normal transaction.
    PIO pio=pp->pio_usb_tx;uint sm=pp->sm_tx,offset=pp->offset_tx;
    uint16_t saved[4];uint32_t divider=pio->sm[sm].clkdiv;
    uint j=root->pin_dp<root->pin_dm?1:2,k=j^3;
    pio_sm_set_enabled(pio,sm,false);
    for(unsigned i=0;i<4;++i)saved[i]=(uint16_t)pio->instr_mem[offset+i];
    pio->instr_mem[offset]=pio_encode_set(pio_pindirs,3)|pio_encode_sideset(2,0)|pio_encode_delay(7);
    pio->instr_mem[offset+1]=pio_encode_nop()|pio_encode_sideset(2,j)|pio_encode_delay(3);
    pio->instr_mem[offset+2]=pio_encode_set(pio_pindirs,0)|pio_encode_sideset(2,j);
    pio->instr_mem[offset+3]=pio_encode_jmp(offset+3)|pio_encode_sideset(2,j);
    SM_SET_CLKDIV(pio,sm,pp->clk_div_ls_tx);
    pio_sm_clkdiv_restart(pio,sm);
    pio_sm_exec(pio,sm,pio_encode_set(pio_pindirs,3)|pio_encode_sideset(2,k));
    pio_sm_exec(pio,sm,pio_encode_jmp(offset)|pio_encode_sideset(2,k));
    gpio_set_outover(root->pin_dp,GPIO_OVERRIDE_NORMAL);
    gpio_set_outover(root->pin_dm,GPIO_OVERRIDE_NORMAL);
    gpio_set_oeover(root->pin_dp,GPIO_OVERRIDE_NORMAL);
    gpio_set_oeover(root->pin_dm,GPIO_OVERRIDE_NORMAL);
    pio_sm_set_enabled(pio,sm,true);
    busy_wait_us(3);
    pio_sm_set_enabled(pio,sm,false);
    for(unsigned i=0;i<4;++i)pio->instr_mem[offset+i]=saved[i];
    pio->sm[sm].clkdiv=divider;
    pio_sm_exec(pio,sm,pp->tx_reset_instr);
    pio_sm_set_enabled(pio,sm,true);
    root->connected=true;root->is_fullspeed=true;root->suspended=false;
    next_frame=time_us_32();ut_delay_ms(10);
}

bool ut_open(uint8_t address, const uint8_t descriptor[7]) {
    if(!PIO_USB_ROOT_PORT(0)->is_fullspeed) {
        unsigned size=descriptor[4]|((unsigned)descriptor[5]<<8),type=descriptor[3]&3;
        if(!size || size>8 || (type!=0 && type!=3) || (!(descriptor[2]&127) && size!=8))return false;
    }
    bool ok = pio_usb_host_endpoint_open(0, address, descriptor, false);
    int i = find_ep(address, descriptor[2]);
    if (i >= 0) {
        completed[i] = UT_PENDING;
        if(address==1 && (descriptor[2]&0x80) && (descriptor[2]&15))receive_slot[descriptor[2]&15]=(uint8_t)(i+1);
    }
    return ok;
}
void ut_ep0(uint8_t address, uint8_t size) {
    pio_usb_host_endpoint_close(0, address, 0);
    const uint8_t desc[7] = {7, 5, 0, 0, size, 0, 0};
    ut_open(address, desc);
}
bool ut_submit(uint8_t address, uint8_t endpoint, uint8_t *data, uint16_t length) {
    int i = find_ep(address, endpoint);
    if (i < 0) return false;
    completed[i] = UT_PENDING;
    return pio_usb_host_endpoint_transfer(0, address, endpoint, data, length);
}
ut_result ut_result_for(uint8_t address, uint8_t endpoint, uint16_t *actual) {
    int i = find_ep(address, endpoint);
    if (i < 0) return UT_ERROR;
    if (actual) *actual = lengths[i];
    return completed[i];
}
static ut_result wait_transfer(uint8_t address, uint8_t endpoint, uint16_t *actual) {
    uint32_t start = time_us_32();
    ut_result result;
    while ((result = ut_result_for(address, endpoint, actual)) == UT_PENDING) {
        ut_pump();
        if ((uint32_t)(time_us_32() - start) > 500000) {
            pio_usb_host_endpoint_abort_transfer(0, address, endpoint);
            return UT_TIMEOUT;
        }
    }
    return result;
}
ut_result ut_control(uint8_t address, const uint8_t setup[8], uint8_t *data, uint16_t *actual) {
    int i = find_ep(address, 0);
    if (i < 0) return UT_ERROR;
    completed[i] = UT_PENDING;
    if (actual) *actual = 0;
    if (!pio_usb_host_send_setup(0, address, setup)) return UT_ERROR;
    ut_result result = wait_transfer(address, 0, NULL);
    if (result != UT_OK) return result;
    uint16_t length = setup[6] | ((uint16_t)setup[7] << 8);
    uint8_t direction = setup[0] & 0x80;
    if (length) {
        if (!ut_submit(address, direction, data, length)) return UT_ERROR;
        result = wait_transfer(address, direction, actual);
        if (result != UT_OK) return result;
    }
    uint8_t status_direction = length && direction ? 0 : 0x80;
    if (!ut_submit(address, status_direction, NULL, 0)) return UT_ERROR;
    return wait_transfer(address, status_direction, NULL);
}
ut_result ut_interrupt_out(uint8_t address,const uint8_t descriptor[7],uint8_t *data,uint16_t length) {
    if(!ut_open(address,descriptor))return UT_ERROR;
    ut_result result=ut_submit(address,descriptor[2],data,length)?wait_transfer(address,descriptor[2],NULL):UT_ERROR;
    pio_usb_host_endpoint_close(0,address,descriptor[2]);
    return result;
}
ut_result ut_transfer_wait(uint8_t address,uint8_t endpoint) { return wait_transfer(address,endpoint,NULL); }
void ut_close_endpoint(uint8_t address,uint8_t endpoint) { pio_usb_host_endpoint_close(0,address,endpoint); }
void ut_set_interval(uint8_t address, uint8_t endpoint, uint8_t interval) {
    int i = find_ep(address, endpoint);
    if (i >= 0) {
        PIO_USB_ENDPOINT(i)->interval = interval;
        PIO_USB_ENDPOINT(i)->interval_counter = 0;
    }
}
void ut_metrics_get(ut_metrics *out) { *out = metrics; }
uint32_t ut_received_us(uint8_t address, uint8_t endpoint) {
    int i=find_ep(address,endpoint);
    return i<0 ? time_us_32() : received_us[i];
}

void ut_idle_output(uint8_t endpoint) { uc_feedback_endpoint=endpoint; }
void __not_in_flash_func(ut_idle_output_service)(void) {
    if(uc_feedback_endpoint && feedback_frame!=next_frame && ut_idle_budget_us()>=250) {
        feedback_frame=next_frame;uc_pio_feedback_slice(uc_feedback_endpoint);
    }
}
void ut_abort(uint8_t address,uint8_t endpoint) { pio_usb_host_endpoint_abort_transfer(0,address,endpoint); }
uint8_t ut_data_toggle(uint8_t address,uint8_t endpoint) {
    int i=find_ep(address,endpoint);return i<0?0:PIO_USB_ENDPOINT(i)->data_id;
}
void ut_set_data_toggle(uint8_t address,uint8_t endpoint,uint8_t toggle) {
    int i=find_ep(address,endpoint);if(i>=0)PIO_USB_ENDPOINT(i)->data_id=toggle;
}

// Runtime control transfers own EP0 only until their status stage completes.
// 0x80 selects the input-first scheduler and excludes both EP0 directions.
static unsigned idle_control_stage;
static uint32_t idle_control_started;
static uint8_t idle_control_setup[8],*idle_control_data;
bool ut_idle_control_begin(uint8_t iface,uint8_t data[48]) {
    if(idle_control_stage || uc_feedback_endpoint)return false;
    int i=find_ep(1,0);if(i<0)return false;
    const uint8_t setup[8]={0x21,9,1,2,iface,0,48,0};
    memcpy(idle_control_setup,setup,8);idle_control_data=data;
    uc_feedback_endpoint=0x80;completed[i]=UT_PENDING;
    if(!pio_usb_host_send_setup(0,1,idle_control_setup)) { uc_feedback_endpoint=0;return false; }
    idle_control_stage=1;idle_control_started=time_us_32();return true;
}
void ut_idle_control_abort(void) {
    if(idle_control_stage)ut_abort(1,0);
    idle_control_stage=0;
    if(uc_feedback_endpoint==0x80)uc_feedback_endpoint=0;
}
ut_result ut_idle_control_service(void) {
    if(!idle_control_stage)return UT_ERROR;
    if((uint32_t)(time_us_32()-idle_control_started)>=20000) {
        ut_idle_control_abort();return UT_TIMEOUT;
    }
    ut_result result=ut_result_for(1,0,NULL);
    if(result!=UT_PENDING) {
        if(result!=UT_OK) { ut_idle_control_abort();return result; }
        if(idle_control_stage==1) {
            if(!ut_submit(1,0,idle_control_data,48)) { ut_idle_control_abort();return UT_ERROR; }
            idle_control_stage=2;
        } else if(idle_control_stage==2) {
            if(!ut_submit(1,0x80,NULL,0)) { ut_idle_control_abort();return UT_ERROR; }
            idle_control_stage=3;
        } else {
            idle_control_stage=0;uc_feedback_endpoint=0;return UT_OK;
        }
    }
    ut_idle_output_service();return UT_PENDING;
}

bool ut_low_speed(void) { return !PIO_USB_ROOT_PORT(0)->is_fullspeed; }
extern bool uc_pio_lowspeed_begin(void);
extern void uc_pio_lowspeed_frame(void);
bool ut_lowspeed_begin(void) { return uc_pio_lowspeed_begin(); }
void __not_in_flash_func(ut_lowspeed_pump)(void) {
    uint32_t now=time_us_32();
    if((int32_t)(now-next_frame)<0)return;
    uint32_t delay=now-next_frame;
    if(delay>50)metrics.late_frames++;
    next_frame+=1000;
    if(delay>=1000)next_frame=now+1000;
    uc_pio_lowspeed_frame();
    uint32_t elapsed=time_us_32()-now;
    if(elapsed>metrics.max_frame_us)metrics.max_frame_us=elapsed;
}
int ut_input_handle(uint8_t endpoint) { return find_ep(1,endpoint); }
ut_result ut_input_result(unsigned handle,uint16_t *actual) {
    *actual=lengths[handle];return completed[handle];
}
bool ut_input_submit(unsigned handle,uint8_t *data,uint16_t length) {
    completed[handle]=UT_PENDING;
    return pio_usb_ll_transfer_start(PIO_USB_ENDPOINT(handle),data,length);
}
uint32_t ut_input_received_us(unsigned handle) { return received_us[handle]; }


// nRF52840 implementation of onx/serial.h: USB CDC-ACM *device* on nrfx_usbd
// (no app_usbd, no app_usbd_cdc_acm).
//
//  - nrfx_usbd's event handler runs in the USBD interrupt. It handles EP0
//    (enumeration + the CDC class requests), endpoint set-up, and moves raw
//    packets in/out of small buffers. It never touches a chunkbuf, never
//    logs, never calls recv_cb.
//
//  - Everything else (all chunkbuf access, line assembly, recv_cb, logging)
//    happens in the main context, from serial_loop() and the serial_* API.
//    So all serial_* calls must be made from that one context, and
//    serial_loop() should be called every few ms or better. If it isn't, the
//    RX ring fills (~1KB) and the OUT endpoint just NAKs the host, so nothing
//    is lost, it only slows down.
//

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

#include <nrf.h>
#include <nrfx_usbd.h>

#include <sync-and-mem.h>

#include <onx/time.h>
#include <onx/log.h>
#include <onx/chunkbuf.h>

#include <onx/serial.h>

#if !defined(BOARD_MAGIC3)

#define SERIAL_READ_BUFFER_SIZE  2048
#define SERIAL_WRITE_BUFFER_SIZE 4096

#define NL_DELIM '\n'

// ---------------------------------------------------------------------------
// USB identity

#ifndef SERIAL_USB_VID
#define SERIAL_USB_VID 0x1915 // Nordic's, as app_usbd used. Use your own for anything you ship.
#endif
#ifndef SERIAL_USB_PID
#define SERIAL_USB_PID 0x520F
#endif
#ifndef SERIAL_USB_MANUFACTURER
#define SERIAL_USB_MANUFACTURER "Onex"
#endif
#ifndef SERIAL_USB_PRODUCT
#define SERIAL_USB_PRODUCT      "Onex serial"
#endif

// Same endpoints as the app_usbd version. These must match the descriptors below.
#define EP_NOTIFY   NRFX_USBD_EPIN2   // 0x82 interrupt IN: CDC notifications (never used)
#define EP_DATA_IN  NRFX_USBD_EPIN1   // 0x81 bulk IN
#define EP_DATA_OUT NRFX_USBD_EPOUT1  // 0x01 bulk OUT

// ---------------------------------------------------------------------------
// Descriptors. Plain (non-const) arrays so they live in RAM and there's no
// question about what EasyDMA can read.

static uint8_t dev_desc[18] = {
  18, 0x01,                               // bLength, device descriptor
  0x00, 0x02,                             // USB 2.00
  0x02, 0x00, 0x00,                       // class: CDC
  NRFX_USBD_EPSIZE,                       // EP0 max packet size
  SERIAL_USB_VID & 0xFF, SERIAL_USB_VID >> 8,
  SERIAL_USB_PID & 0xFF, SERIAL_USB_PID >> 8,
  0x00, 0x01,                             // device release 1.00
  1, 2, 3,                                // manufacturer, product, serial strings
  1                                       // one configuration
};

static uint8_t cfg_desc[67] = {
  // configuration: 2 interfaces, bus powered, 100mA
  9, 0x02, 67, 0, 2, 1, 0, 0x80, 50,
  // interface 0: CDC communication, ACM, AT commands (V.250)
  9, 0x04, 0, 0, 1, 0x02, 0x02, 0x01, 0,
  //   CDC header, CDC 1.10
  5, 0x24, 0x00, 0x10, 0x01,
  //   call management: none handled, data interface is 1
  5, 0x24, 0x01, 0x00, 1,
  //   ACM: line coding + serial state
  4, 0x24, 0x02, 0x02,
  //   union: master 0, slave 1
  5, 0x24, 0x06, 0, 1,
  //   notification endpoint 0x82: interrupt, 8 bytes, 255ms
  7, 0x05, 0x82, 0x03, 8, 0, 255,
  // interface 1: CDC data, 2 endpoints
  9, 0x04, 1, 0, 2, 0x0A, 0x00, 0x00, 0,
  //   bulk OUT 0x01
  7, 0x05, 0x01, 0x02, 64, 0, 0,
  //   bulk IN 0x81
  7, 0x05, 0x81, 0x02, 64, 0, 0,
};

static uint8_t lang_desc[4] = { 4, 0x03, 0x09, 0x04 }; // English (US)

#define STR_MAX 31
static uint8_t str_buf[2 + 2 * STR_MAX];
static char    serial_str[17];

static void make_serial_str(void){
  static const char hex[] = "0123456789ABCDEF";
  uint32_t id[2] = { NRF_FICR->DEVICEID[1], NRF_FICR->DEVICEID[0] };
  for(int i = 0; i < 16; i++){
    serial_str[i] = hex[(id[i / 8] >> (28 - 4 * (i % 8))) & 0xF];
  }
  serial_str[16] = 0;
}

static const uint8_t* string_desc(uint8_t index){
  const char* s;
  switch(index){
    case 0: return lang_desc;
    case 1: s = SERIAL_USB_MANUFACTURER; break;
    case 2: s = SERIAL_USB_PRODUCT;      break;
    case 3: s = serial_str;              break;
    default: return 0;
  }
  uint8_t n = 0;
  while(s[n] && n < STR_MAX){
    str_buf[2 + 2 * n] = (uint8_t)s[n];
    str_buf[3 + 2 * n] = 0;
    n++;
  }
  str_buf[0] = 2 + 2 * n;
  str_buf[1] = 0x03;
  return str_buf;
}

// ---------------------------------------------------------------------------
// State

static volatile bool initialised = false;
static volatile bool connected = false;

static volatile channel_recv_cb recv_cb = 0;

// Written by the USBD interrupt, read by main
static volatile bool    configured = false;   // host did SET_CONFIGURATION 1
static volatile bool    dtr = false;          // host has the port open (DTR set)
static volatile uint8_t config_value = 0;

// Main only
static bool     usb_enabled = false;
static bool     usb_started = false;
static bool     last_dtr = false;
static uint32_t port_opened_at = 0;

static chunkbuf* serial_read_buf  = 0;
static chunkbuf* serial_write_buf = 0;

// ---------------------------------------------------------------------------
// RX: the interrupt receives one packet at a time into a ring of slots; main
// drains the ring. When the ring is full the OUT endpoint is simply not re-armed
// and the host gets NAKs until main catches up.

#define RX_SLOTS 16 // must divide 256: the counters below are uint8_t

static uint8_t           rx_slot[RX_SLOTS][NRFX_USBD_EPSIZE];
static uint8_t           rx_slot_len[RX_SLOTS];
static volatile uint8_t  rx_head = 0;   // next slot to fill (interrupt)
static uint8_t           rx_tail = 0;   // next slot to drain (main)
static volatile bool     out_armed = false;

// Interrupt context, or main context with interrupts off
static void try_arm_out(void){
  if(!configured) return;
  if((uint8_t)(rx_head - rx_tail) >= RX_SLOTS){
    out_armed = false; // full: leave unarmed, main re-arms once it has drained
    return;
  }
  nrfx_usbd_transfer_t t = {
    .p_data = { .rx = rx_slot[rx_head % RX_SLOTS] },
    .size   = NRFX_USBD_EPSIZE,
    .flags  = 0,
  };
  out_armed = (nrfx_usbd_ep_transfer(EP_DATA_OUT, &t) == NRFX_SUCCESS);
}

// ---------------------------------------------------------------------------
// TX: main fills tx_block from serial_write_buf and starts a transfer; the
// interrupt just clears tx_busy when it completes.

#define TX_BLOCK 512 // bytes per bulk IN transfer, nrfx splits it into packets

static uint8_t       tx_block[TX_BLOCK];
static volatile bool tx_busy = false;

// ---------------------------------------------------------------------------
// Interrupt-context code from here to usbd_event_handler()

static uint8_t line_coding[7] = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 }; // 115200 8N1, nominal only
static uint8_t ctrl_buf[8];   // small control IN responses
static uint8_t ctrl_rx[8];    // control OUT data stage
static bool    ctrl_out_expected = false;

static void usb_configure(void){
  if(configured) return;
  nrfx_usbd_ep_enable(EP_NOTIFY);
  nrfx_usbd_ep_enable(EP_DATA_IN);
  nrfx_usbd_ep_enable(EP_DATA_OUT);
  nrfx_usbd_ep_dtoggle_clear(EP_NOTIFY);
  nrfx_usbd_ep_dtoggle_clear(EP_DATA_IN);
  nrfx_usbd_ep_dtoggle_clear(EP_DATA_OUT);
  config_value = 1;
  configured = true;
  tx_busy = false;
  try_arm_out();
}

static void usb_unconfigure(void){
  if(!configured) return;
  configured = false;
  config_value = 0;
  dtr = false;
  tx_busy = false;
  out_armed = false;
  nrfx_usbd_ep_disable(EP_NOTIFY);
  nrfx_usbd_ep_disable(EP_DATA_IN);
  nrfx_usbd_ep_disable(EP_DATA_OUT);
}

static void usb_bus_reset(void){
  nrfx_usbd_ep_default_config();
  configured = false;
  config_value = 0;
  dtr = false;
  tx_busy = false;
  out_armed = false;
  ctrl_out_expected = false;
}

// Control IN data stage. The status stage is acknowledged in ep_event() once
// the data has gone: the driver does not do that for us (usbmon showed the host
// receiving the whole descriptor and then timing out on the status stage).
static void ctrl_in(const void* data, size_t len, uint16_t wLength){
  if(len > wLength) len = wLength;
  nrfx_usbd_transfer_t t = {
    .p_data = { .tx = data },
    .size   = len,
    // a short answer that ends exactly on a packet boundary needs a ZLP
    .flags  = (len && len < wLength && (len % NRFX_USBD_EPSIZE) == 0)? NRFX_USBD_TRANSFER_ZLP_FLAG: 0,
  };
  if(nrfx_usbd_ep_transfer(NRFX_USBD_EPIN0, &t) != NRFX_SUCCESS) nrfx_usbd_setup_stall();
}

static void ack(void){ nrfx_usbd_setup_clear(); } // no data stage / data stage done

// Standard requests. Return false to stall.
static bool std_request(const nrfx_usbd_setup_t* s){
  bool    in        = s->bmRequestType & 0x80;
  uint8_t recipient = s->bmRequestType & 0x1F; // 0 device, 1 interface, 2 endpoint

  switch(s->bRequest){

    case 0x06: { // GET_DESCRIPTOR
      if(!in || recipient != 0) return false;
      uint8_t type  = s->wValue >> 8;
      uint8_t index = s->wValue & 0xFF;
      if(type == 0x01){ ctrl_in(dev_desc, sizeof(dev_desc), s->wLength); return true; }
      if(type == 0x02 && index == 0){ ctrl_in(cfg_desc, sizeof(cfg_desc), s->wLength); return true; }
      if(type == 0x03){
        const uint8_t* d = string_desc(index);
        if(!d) return false;
        ctrl_in(d, d[0], s->wLength);
        return true;
      }
      return false; // device qualifier etc: full-speed only device
    }

    case 0x05: // SET_ADDRESS: the hardware does it
      ack();
      return true;

    case 0x09: { // SET_CONFIGURATION
      uint8_t v = s->wValue & 0xFF;
      if(v > 1) return false;
      if(v) usb_configure(); else usb_unconfigure();
      ack();
      return true;
    }

    case 0x08: // GET_CONFIGURATION
      ctrl_buf[0] = config_value;
      ctrl_in(ctrl_buf, 1, s->wLength);
      return true;

    case 0x00: // GET_STATUS: not self powered, no remote wakeup; endpoints report halt
      ctrl_buf[0] = (recipient == 2 && nrfx_usbd_ep_stall_check(s->wIndex & 0xFF))? 1: 0;
      ctrl_buf[1] = 0;
      ctrl_in(ctrl_buf, 2, s->wLength);
      return true;

    case 0x0A: // GET_INTERFACE: only alternate setting 0
      ctrl_buf[0] = 0;
      ctrl_in(ctrl_buf, 1, s->wLength);
      return true;

    case 0x0B: // SET_INTERFACE
      if(s->wValue != 0) return false;
      ack();
      return true;

    case 0x01: { // CLEAR_FEATURE
      if(recipient == 2 && s->wValue == 0){ // ENDPOINT_HALT
        uint8_t ep = s->wIndex & 0xFF;
        if(ep != EP_DATA_IN && ep != EP_DATA_OUT && ep != EP_NOTIFY) return false;
        nrfx_usbd_ep_stall_clear(ep);
        nrfx_usbd_ep_dtoggle_clear(ep);
        ack();
        return true;
      }
      return false;
    }
  }
  return false;
}

// CDC class requests, all addressed to interface 0. Return false to stall.
static bool class_request(const nrfx_usbd_setup_t* s){
  bool in = s->bmRequestType & 0x80;
  if((s->bmRequestType & 0x1F) != 1 || s->wIndex != 0) return false;

  switch(s->bRequest){

    case 0x20: { // SET_LINE_CODING: 7 bytes arrive in the data stage
      if(in || s->wLength != sizeof(line_coding)) return false;
      nrfx_usbd_transfer_t t = {
        .p_data = { .rx = ctrl_rx },
        .size   = sizeof(line_coding),
        .flags  = 0,
      };
      ctrl_out_expected = true;
      nrfx_usbd_setup_data_clear(); // VERIFY: ordering of this vs the transfer below
      if(nrfx_usbd_ep_transfer(NRFX_USBD_EPOUT0, &t) != NRFX_SUCCESS){
        ctrl_out_expected = false;
        return false;
      }
      return true; // finished in ep_event() when the data stage is done
    }

    case 0x21: // GET_LINE_CODING
      if(!in) return false;
      ctrl_in(line_coding, sizeof(line_coding), s->wLength);
      return true;

    case 0x22: // SET_CONTROL_LINE_STATE: bit 0 = DTR, bit 1 = RTS
      if(in || s->wLength) return false;
      dtr = s->wValue & 1;
      ack();
      return true;

    case 0x23: // SEND_BREAK
      ack();
      return true;
  }
  return false;
}

static void setup_handler(void){
  nrfx_usbd_setup_t s;
  nrfx_usbd_setup_get(&s);

  uint8_t type = (s.bmRequestType >> 5) & 3; // 0 standard, 1 class
  bool ok = false;
  if(type == 0)      ok = std_request(&s);
  else if(type == 1) ok = class_request(&s);

  if(!ok) nrfx_usbd_setup_stall();
}

static void ep_event(nrfx_usbd_ep_t ep, nrfx_usbd_ep_status_t status){

  if(ep == NRFX_USBD_EPOUT0){ // data stage of SET_LINE_CODING
    if(status == NRFX_USBD_EP_WAITING) return;
    if(status == NRFX_USBD_EP_OK && ctrl_out_expected){
      memcpy(line_coding, ctrl_rx, sizeof(line_coding));
      ctrl_out_expected = false;
      ack();
    }
    else{
      ctrl_out_expected = false;
      nrfx_usbd_setup_stall();
    }
  }
  else
  if(ep == NRFX_USBD_EPIN0){ // data stage of a control IN request is done: acknowledge the status stage
    if(status == NRFX_USBD_EP_OK)           ack();
    else if(status != NRFX_USBD_EP_WAITING) nrfx_usbd_setup_stall();
  }
  else
  if(ep == EP_DATA_OUT){
    if(status == NRFX_USBD_EP_OK){
      rx_slot_len[rx_head % RX_SLOTS] = (uint8_t)nrfx_usbd_epout_size_get(EP_DATA_OUT);
      __DMB();
      rx_head++;      // publish the slot to main
      out_armed = false;
      try_arm_out();
    }
    else if(status != NRFX_USBD_EP_WAITING){
      out_armed = false; // aborted etc: main or the next SET_CONFIGURATION re-arms
    }
  }
  else
  if(ep == EP_DATA_IN){
    if(status == NRFX_USBD_EP_OK) tx_busy = false;
  }
}

static void usbd_event_handler(nrfx_usbd_evt_t const* p_event){
  switch(p_event->type){
    case NRFX_USBD_EVT_RESET:
      usb_bus_reset();
      break;
    case NRFX_USBD_EVT_SETUP:
      setup_handler();
      break;
    case NRFX_USBD_EVT_EPTRANSFER:
      ep_event(p_event->data.eptransfer.ep, p_event->data.eptransfer.status);
      break;
    default: // SOF (not enabled), SUSPEND, RESUME, WUREQ: nothing to do
      break;
  }
}

// ---------------------------------------------------------------------------
// Main-context code from here on

static bool port_is_open(void){
  return usb_started && configured && dtr;
}

// Receive: assemble lines, then drop them into serial_read_buf. Lines are
// terminated by '\n' or '\r' (so CR, LF and CRLF terminals all work); each
// is stored with a single '\n' terminator, which is what serial_read() looks
// for. Empty lines are ignored, over-long lines are discarded whole.

static void received(char* buf, uint16_t len){
  if(!chunkbuf_writable(serial_read_buf, len, -1)){
    log_write("srb full %d %d\n", len, chunkbuf_current_size(serial_read_buf));
    //log_flash(1,0,0);
    return;
  }
  chunkbuf_write(serial_read_buf, buf, len, -1);
  channel_recv_cb cb = recv_cb;
  if(cb) cb(false, "serial");
}

#define INPUT_BUF_SIZE 1024
static char     in_buf[INPUT_BUF_SIZE];
static uint16_t in_len = 0;
static bool     in_overflow = false;

static void usb_rx(const uint8_t* data, uint16_t len){
  for(uint16_t i = 0; i < len; i++){
    char c = (char)data[i];

    if(c == '\n' || c == '\r'){
      if(in_overflow){ in_overflow = false; in_len = 0; continue; } // end of a discarded long line
      if(in_len){
        in_buf[in_len++] = NL_DELIM;
        received(in_buf, in_len);
        in_len = 0;
      }
      continue;
    }
    if(in_overflow) continue;
    if(in_len >= INPUT_BUF_SIZE - 1){
      log_write("serial line too long, discarding\n");
      in_overflow = true;
      in_len = 0;
      continue;
    }
    in_buf[in_len++] = c;
  }
}

static void rx_poll(void){
  while(rx_tail != rx_head){
    uint8_t i = rx_tail % RX_SLOTS;
    usb_rx(rx_slot[i], rx_slot_len[i]);
    rx_tail++;
  }
  if(usb_started){
    CRITICAL_SECTION c;
    CRITICAL_SECTION_INIT(c);
    CRITICAL_SECTION_ENTER(c);

    if(configured && !out_armed) try_arm_out();

    CRITICAL_SECTION_EXIT(c);
  }
}

// Start the next bulk IN transfer, if idle and there's something to send
static bool usb_tx_kick(void){
  if(!port_is_open()) return false;
  if(tx_busy) return true; // serial_loop() calls this again after it completes

  int16_t s = chunkbuf_read(serial_write_buf, (char*)tx_block, TX_BLOCK, -1);
  // size could be -ve if error
  if(s <= 0) return true;

  nrfx_usbd_transfer_t t = {
    .p_data = { .tx = tx_block },
    .size   = (size_t)s,
    // a block ending exactly on a packet boundary needs a ZLP, or the host
    // doesn't know the data has ended
    .flags  = ((s % NRFX_USBD_EPSIZE) == 0)? NRFX_USBD_TRANSFER_ZLP_FLAG: 0,
  };
  tx_busy = true;
  if(nrfx_usbd_ep_transfer(EP_DATA_IN, &t) != NRFX_SUCCESS){
    tx_busy = false;
    log_flash(1,0,0);
    return false;
  }
  return true;
}

// VBUS / regulator handling, replacing app_usbd's power event handler:
// VBUS detected -> enable; regulator output ready -> start (connects the
// pull-up); VBUS gone -> stop + disable
static void power_poll(void){
  uint32_t st = NRF_POWER->USBREGSTATUS;
  bool vbus  = st & POWER_USBREGSTATUS_VBUSDETECT_Msk;
  bool ready = st & POWER_USBREGSTATUS_OUTPUTRDY_Msk;

  if(vbus && !usb_enabled){
    nrfx_usbd_enable();
    usb_enabled = true;
  }
  if(vbus && ready && usb_enabled && !usb_started){
    nrfx_usbd_start(false); // no SOF events
    usb_started = true;
  }
  if(!vbus){
    if(usb_started){
      nrfx_usbd_stop();
      usb_started = false;
      // the interrupt is off now, so these are safe to reset from here
      configured = false;
      config_value = 0;
      dtr = false;
      tx_busy = false;
      out_armed = false;
    }
    if(usb_enabled){
      nrfx_usbd_disable();
      usb_enabled = false;
    }
  }
}

// ---------------------------------------------------------------------------
// Public API

bool serial_init(list* ttys, uint32_t baudrate, channel_recv_cb cb) {

    (void)ttys;     // not used yet
    (void)baudrate; // not used yet
    recv_cb = cb;

    if(initialised) return true;

    serial_read_buf  = chunkbuf_new(SERIAL_READ_BUFFER_SIZE, false);
    serial_write_buf = chunkbuf_new(SERIAL_WRITE_BUFFER_SIZE, false);
    if(!serial_read_buf || !serial_write_buf){ log_flash(1,0,0); return false; }

    make_serial_str();

    if(nrfx_usbd_init(usbd_event_handler) != NRFX_SUCCESS){ log_flash(1,0,0); return false; }
    nrfx_usbd_ep_default_config();

    initialised = true;

    power_poll(); // if VBUS is already there, start straight away

    return true;
}

// don't put any logging in here!
static uint8_t get_ready_state(){
  if(!initialised) return SERIAL_STARTING;
  bool powered = NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_VBUSDETECT_Msk;
  bool ready   = NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_OUTPUTRDY_Msk;
  if(!powered && !ready) return SERIAL_NOT_POWERED_OR_READY;
  if( powered && !ready) return SERIAL_POWERED_NOT_READY;
  if( powered &&  ready) return SERIAL_READY;
  return 99; // not powered but still somehow ready!
}

uint8_t serial_status(){ return get_ready_state(); }

uint8_t serial_ready_state(){
  uint32_t start = time_ms();
  while(get_ready_state() != SERIAL_READY && time_ms() - start < 100){
    serial_loop();
    time_delay_ms(1);
  }
  return get_ready_state();
}

bool serial_connected(){
  if(get_ready_state() != SERIAL_READY){
    connected = false;
  }
  return connected;
}

bool serial_loop() {
  if(!initialised) return false;

  power_poll();

  // the host opening / closing the port (DTR)
  bool d = dtr;
  if(d && !last_dtr){
    port_opened_at = time_ms();
    in_len = 0; in_overflow = false;
  }
  if(!d && last_dtr){
    connected = false;
    port_opened_at = 0;
    in_len = 0; in_overflow = false;
    char junk[64];
    while(chunkbuf_read(serial_write_buf, junk, sizeof(junk), -1) > 0){} // nobody to send the rest to
  }
  last_dtr = d;

  if(port_opened_at && time_ms() > port_opened_at + 1000){
    if(recv_cb){
      port_opened_at = 0;
      connected = true;
      recv_cb(true, "serial");
    }
    else{
      if(time_ms() > port_opened_at + 5000){
        port_opened_at = 0;
        connected = true;
      }
    }
  }
  if(get_ready_state() != SERIAL_READY){
    connected = false;
  }

  rx_poll();
  usb_tx_kick();

  return true;
}

uint16_t serial_available(){
  if(!initialised) return 0;
  return chunkbuf_current_size(serial_read_buf);
}

int16_t serial_read(char* buf, uint16_t len) {
  if(!initialised) return 0;
  uint16_t r = chunkbuf_readable(serial_read_buf, NL_DELIM);
  if(!r) return 0;
  if(r > len){
    log_flash(1,0,0); // can fill whole buffer without seeing delim
    log_write("**** %d > %d\n", r, len);
    return 0;
  }
  int16_t rr = chunkbuf_read(serial_read_buf, buf, len, NL_DELIM);
  return rr;
}

static uint16_t serial_write_delim(char* tty, char* buf, uint16_t len, bool delim);

uint16_t serial_write(char* tty, char* buf, uint16_t len) {
  return serial_write_delim(tty, buf, len, true);
}

int16_t serial_printf(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  int16_t len = serial_vprintf(fmt, args);
  va_end(args);
  return len;
}

#define PRINT_BUF_SIZE 1024
static char print_buf[PRINT_BUF_SIZE];

int16_t serial_vprintf(const char* fmt, va_list args) {
  if(!initialised) return 0;
  int r = vsnprintf(print_buf, PRINT_BUF_SIZE, fmt, args);
  if(r < 0 || r >= PRINT_BUF_SIZE){
    log_flash(1,0,0);
    return 0;
  }
  return serial_write_delim("all", print_buf, r, false);
}

static uint16_t serial_write_delim(char* tty, char* buf, uint16_t len, bool delim) {

  // nobody has the port open: don't build up stale output
  if(!initialised || !port_is_open()) return 0;

  usb_tx_kick(); // a finished transfer may have freed room; the interrupt handles USB, but only main refills

  if(!chunkbuf_writable(serial_write_buf, len, delim? NL_DELIM: -1)){
    log_flash(1,0,0); // no room for this size
    return 0;
  }
  chunkbuf_write(serial_write_buf, buf, len, delim? NL_DELIM: -1);

  if(!usb_tx_kick()){
    return 0;
  }
  return len;
}

#else // BOARD_MAGIC3
// use src/onl/serial-stub.c instead // REVISIT
bool     serial_init(list* ttys, uint32_t baudrate, channel_recv_cb cb){ return false; }
uint8_t  serial_ready_state(){ return SERIAL_NOT_POWERED_OR_READY; }
uint8_t  serial_status(){      return SERIAL_NOT_POWERED_OR_READY; }
bool     serial_connected(){   return false; }
uint16_t serial_available(){ return 0; }
int16_t  serial_read(char* buf, uint16_t len){ return 0; }
uint16_t serial_write(char* tty, char* buf, uint16_t len){ return 0; }
int16_t  serial_printf(const char* fmt, ...){ return 0; }
int16_t  serial_vprintf(const char* fmt, va_list args){ return 0; }
bool     serial_loop(){ return false; };

#endif

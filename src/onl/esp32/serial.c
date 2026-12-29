
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdarg.h>

#include <esp_err.h>
#include <usb/usb_host.h>

#include <onx/time.h>
#include <onx/log.h>
#include <lib/chunkbuf.h>

#include <onx/serial.h>

#include <tab5-i2c.h>

#define NL_DELIM '\n'

#define TX_BLOCK     512  // bytes per bulk OUT transfer
#define RX_XFER_SIZE 512  // bulk IN transfer size (rounded up to a multiple of the endpoint's max packet size)

// ---------------------------------------------------------------------------

typedef enum {
  DEV_NONE = 0,  // nothing attached
  DEV_SEEN,      // device attached, not (yet) usable
  DEV_OPEN       // CDC device open, DTR/RTS asserted, IN transfer running
} dev_state_t;

static volatile bool        initialised = false;
static volatile bool        connected = false;
static volatile dev_state_t dev_state = DEV_NONE;

static volatile channel_recv_cb recv_cb = 0;
static volatile bool            port_opened=false;

static uint32_t line_baudrate = 115200;

static chunkbuf* serial_read_buf  = 0;
static chunkbuf* serial_write_buf = 0;

static usb_host_client_handle_t client = 0;
static usb_device_handle_t      dev = 0;
static uint8_t                  pending_addr = 0;   // newly attached device to open
static bool                     iface_claimed = false;
static bool                     cleanup_pending = false;
static bool                     cleanup_halted = false;
static uint32_t                 cleanup_started = 0;
static int                      inflight = 0;       // submitted transfers whose callback hasn't run

// CDC interface info, from the config descriptor
static uint8_t  comm_if = 0xFF;  // CDC communication interface (control requests go here)
static uint8_t  data_if = 0xFF;  // CDC data interface (bulk endpoints)
static uint8_t  data_alt = 0;
static uint8_t  ep_in = 0, ep_out = 0;
static uint16_t mps_in = 64;

static usb_transfer_t* xfer_in   = 0;
static usb_transfer_t* xfer_out  = 0;
static usb_transfer_t* xfer_ctrl = 0;

// ---------------------------------------------------------------------------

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

static char     in_buf[INPUT_BUF_SIZE];
static uint16_t in_len = 0;
static bool     in_overflow = false;

static void usb_rx(const uint8_t* data, uint16_t len){
  for(uint16_t i = 0; i < len; i++){
    char c = (char)data[i];

    if(c == '\n' || c == '\r'){
      if(in_overflow){ in_overflow = false; in_len = 0; continue; } // discarded long line
      if(in_len){
        in_buf[in_len++] = NL_DELIM; // always hand over '\n'-terminated lines
        received(in_buf, in_len);
        in_len = 0;
      }
      continue; // empty lines ignored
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

// ---------------------------------------------------------------------------

static volatile bool write_loop_in_progress = false;

static bool do_usb_write_block(bool first_write){

  if(first_write && write_loop_in_progress) return true;
  if(dev_state != DEV_OPEN || cleanup_pending){
    write_loop_in_progress = false;
    return false;
  }
  write_loop_in_progress = true;

  int16_t s = chunkbuf_read(serial_write_buf, (char*)xfer_out->data_buffer, TX_BLOCK, -1);
  // size could be -ve if error

  if(s <= 0){
    write_loop_in_progress = false;
    return true;
  }

  xfer_out->num_bytes = s;
  if(usb_host_transfer_submit(xfer_out) != ESP_OK){
    log_flash(1,0,0);
    write_loop_in_progress = false;
    return false;
  }
  inflight++;
  return true;
}

static void out_cb(usb_transfer_t* x){ // TX_DONE
  inflight--;
  write_loop_in_progress = false;
  if(cleanup_pending) return;
  if(x->status != USB_TRANSFER_STATUS_COMPLETED){
    log_flash(1,0,0);
    return;
  }
  do_usb_write_block(false);
}

static void in_cb(usb_transfer_t* x){ // RX_DONE

  inflight--;
  if(cleanup_pending || dev_state != DEV_OPEN) return;

  if(x->status == USB_TRANSFER_STATUS_COMPLETED && x->actual_num_bytes){
    usb_rx(x->data_buffer, (uint16_t)x->actual_num_bytes);
  }
  if(x->status == USB_TRANSFER_STATUS_NO_DEVICE ||
     x->status == USB_TRANSFER_STATUS_CANCELED) return;

  if(usb_host_transfer_submit(x) == ESP_OK) inflight++;
  else log_flash(1,0,0);
}

// control transfers (SET_LINE_CODING then SET_CONTROL_LINE_STATE), chained
typedef enum { STAGE_IDLE, STAGE_LINECODING, STAGE_DTR } ctrl_stage_t;
static ctrl_stage_t stage = STAGE_IDLE;

static void ctrl_cb(usb_transfer_t* x);

static bool submit_ctrl(uint8_t request, uint16_t wValue, const uint8_t* payload, uint16_t plen){
  usb_setup_packet_t* s = (usb_setup_packet_t*)xfer_ctrl->data_buffer;
  s->bmRequestType = 0x21;       // host->device, class, interface
  s->bRequest      = request;
  s->wValue        = wValue;
  s->wIndex        = comm_if;
  s->wLength       = plen;
  if(plen) memcpy(xfer_ctrl->data_buffer + USB_SETUP_PACKET_SIZE, payload, plen);

  xfer_ctrl->device_handle    = dev;
  xfer_ctrl->bEndpointAddress = 0;
  xfer_ctrl->callback         = ctrl_cb;
  xfer_ctrl->context          = NULL;
  xfer_ctrl->num_bytes        = USB_SETUP_PACKET_SIZE + plen;

  if(usb_host_transfer_submit_control(client, xfer_ctrl) != ESP_OK) return false;
  inflight++;
  return true;
}

static void start_in(){
  xfer_in->device_handle    = dev;
  xfer_in->bEndpointAddress = ep_in;
  xfer_in->callback         = in_cb;
  xfer_in->context          = NULL;
  xfer_in->num_bytes        = mps_in * ((RX_XFER_SIZE + mps_in - 1) / mps_in);
  if(xfer_in->num_bytes > xfer_in->data_buffer_size) xfer_in->num_bytes = xfer_in->data_buffer_size;
  if(usb_host_transfer_submit(xfer_in) == ESP_OK) inflight++;
  else log_write("serial: IN submit failed\n");
}

static void ctrl_cb(usb_transfer_t* x){
  inflight--;
  if(cleanup_pending) return;
  bool ok = (x->status == USB_TRANSFER_STATUS_COMPLETED);

  if(stage == STAGE_LINECODING){
    if(!ok) log_write("serial: line coding not accepted (ignored)\n");
    stage = STAGE_DTR;
    // DTR+RTS: the nRF's APP_USBD_CDC_ACM_USER_EVT_PORT_OPEN fires on this
    if(!submit_ctrl(0x22, 0x0003, NULL, 0)){
      stage = STAGE_IDLE;
      log_write("serial: DTR submit failed\n");
    }
  }
  else
  if(stage == STAGE_DTR){
    stage = STAGE_IDLE;
    if(!ok){ log_write("serial: DTR/RTS failed\n"); return; }
    dev_state   = DEV_OPEN;
    port_opened = true;
    start_in();
  }
}

// ---------------------------------------------------------------------------

// walk the config descriptor: first CDC comm interface (class 0x02) and
// first CDC data interface (class 0x0A) with bulk IN + OUT endpoints
static bool parse_cdc(const uint8_t* p, uint16_t total){
  uint8_t cur_class = 0xFF, cur_num = 0, cur_alt = 0;
  comm_if = 0xFF; data_if = 0xFF; ep_in = 0; ep_out = 0;

  uint16_t off = 0;
  while(off + 2 <= total){
    uint8_t l = p[off], t = p[off + 1];
    if(l < 2 || off + l > total) break;

    if(t == 4 && l >= 9){ // interface descriptor
      cur_num   = p[off + 2];
      cur_alt   = p[off + 3];
      cur_class = p[off + 5];
      if(cur_class == 0x02 && comm_if == 0xFF) comm_if = cur_num;
    }
    else
    if(t == 5 && l >= 7 && cur_class == 0x0A){ // endpoint of a CDC data interface
      uint8_t  addr = p[off + 2];
      uint8_t  attr = p[off + 3];
      uint16_t mps  = p[off + 4] | (p[off + 5] << 8);
      if((attr & 3) == 2){ // bulk
        if((addr & 0x80) && !ep_in){  ep_in = addr; mps_in = mps; data_if = cur_num; data_alt = cur_alt; }
        if(!(addr & 0x80) && !ep_out) ep_out = addr;
      }
    }
    off += l;
  }
  return comm_if != 0xFF && data_if != 0xFF && ep_in && ep_out && mps_in;
}

static void open_device(uint8_t addr){

  if(usb_host_device_open(client, addr, &dev) != ESP_OK){
    dev = 0;
    log_write("serial: device open failed\n");
    return;
  }

  // from here on, keep the device open even if it isn't usable: that way we
  // still get DEV_GONE when it's unplugged.
  const usb_config_desc_t* cfg = 0;
  if(usb_host_get_active_config_descriptor(dev, &cfg) != ESP_OK){
    log_write("serial: not a CDC device\n");
    return;
  }
  if(!parse_cdc((const uint8_t*)cfg, cfg->wTotalLength)){
    log_write("serial: not a CDC device\n");
    return;
  }

  if(usb_host_interface_claim(client, dev, data_if, data_alt) != ESP_OK){
    log_write("serial: interface claim failed\n");
    return;
  }
  iface_claimed = true;

  if(usb_host_transfer_alloc(TX_BLOCK, 0, &xfer_out) != ESP_OK){
    log_write("serial: transfer alloc failed\n");
    return;
  }
  if(usb_host_transfer_alloc(RX_XFER_SIZE + 512, 0, &xfer_in) != ESP_OK){
    log_write("serial: transfer alloc failed\n");
    return;
  }
  if(usb_host_transfer_alloc(USB_SETUP_PACKET_SIZE + 16, 0, &xfer_ctrl) != ESP_OK){
    log_write("serial: transfer alloc failed\n");
    return;
  }

  xfer_out->device_handle    = dev;
  xfer_out->bEndpointAddress = ep_out;
  xfer_out->callback         = out_cb;
  xfer_out->context          = NULL;

  // stage 1: SET_LINE_CODING (nominal for CDC; the nRF ignores it)
  uint8_t lc[7] = {
    (uint8_t)(line_baudrate), (uint8_t)(line_baudrate >> 8),
    (uint8_t)(line_baudrate >> 16), (uint8_t)(line_baudrate >> 24),
    0, 0, 8 // 1 stop bit, no parity, 8 data bits
  };
  stage = STAGE_LINECODING;
  if(!submit_ctrl(0x20, 0, lc, sizeof(lc))){
    stage = STAGE_IDLE;
    log_write("serial: control submit failed\n");
  }
}

static void client_event_cb(const usb_host_client_event_msg_t* msg, void* arg){
  log_write("client_event_cb\n");
  switch(msg->event){
    case USB_HOST_CLIENT_EVENT_NEW_DEV:
      pending_addr = msg->new_dev.address;
      if(!dev) dev_state = DEV_SEEN;
      break;
    case USB_HOST_CLIENT_EVENT_DEV_GONE:
      if(dev && msg->dev_gone.dev_hdl == dev){
        dev_state = DEV_NONE;
        connected = false;
        stage = STAGE_IDLE;
        cleanup_pending = true;
        cleanup_halted = false;
        cleanup_started = time_ms();
      }
      break;
    default:
      break;
  }
}

// tear down once every submitted transfer has come back
static void do_cleanup(){

  if(!cleanup_pending) return;

  if(!cleanup_halted){
    if(ep_in){  usb_host_endpoint_halt(dev, ep_in);  usb_host_endpoint_flush(dev, ep_in); }
    if(ep_out){ usb_host_endpoint_halt(dev, ep_out); usb_host_endpoint_flush(dev, ep_out); }
    cleanup_halted = true;
  }
  if(inflight > 0){
    if(time_ms() - cleanup_started < 1000) return;
    log_write("serial: cleanup timeout, %d transfers outstanding\n", inflight);
  }

  if(xfer_in){   usb_host_transfer_free(xfer_in);   xfer_in = 0; }
  if(xfer_out){  usb_host_transfer_free(xfer_out);  xfer_out = 0; }
  if(xfer_ctrl){ usb_host_transfer_free(xfer_ctrl); xfer_ctrl = 0; }
  if(iface_claimed){ usb_host_interface_release(client, dev, data_if); iface_claimed = false; }
  usb_host_device_close(client, dev);
  dev = 0;

  inflight = 0;
  ep_in = ep_out = 0;
  comm_if = data_if = 0xFF;
  write_loop_in_progress = false;
  in_len = 0; in_overflow = false;
  cleanup_pending = false;
  if(!pending_addr) dev_state = DEV_NONE;
}

// ---------------------------------------------------------------------------

bool serial_init(list* ttys, uint32_t baudrate, channel_recv_cb cb) {

  (void)ttys; // not used yet
  recv_cb = cb;
  if(baudrate) line_baudrate = baudrate; // only sent as CDC line coding for now

  if(initialised) return true;

  serial_read_buf  = chunkbuf_new(SERIAL_READ_BUFFER_SIZE, false);
  serial_write_buf = chunkbuf_new(SERIAL_WRITE_BUFFER_SIZE, false);
  if(!serial_read_buf || !serial_write_buf){ log_flash(1,0,0); return false; }

  if(tab5_i2c_usb_vbus(true) != ESP_OK) log_write("serial: couldn't enable USB-A VBUS\n");

  const usb_host_config_t host_config = {
    .skip_phy_setup = false,
    .intr_flags     = ESP_INTR_FLAG_LEVEL1,
  };
  if(usb_host_install(&host_config) != ESP_OK){ log_flash(1,0,0); return false; }

  const usb_host_client_config_t client_config = {
    .is_synchronous    = false,
    .max_num_event_msg = 5,
    .async = {
      .client_event_callback = client_event_cb,
      .callback_arg          = NULL,
    },
  };
  if(usb_host_client_register(&client_config, &client) != ESP_OK){ log_flash(1,0,0); return false; }

  initialised = true;

  return true;
}

// don't put any logging in here!
static uint8_t get_ready_state(){
  if(!initialised) return SERIAL_STARTING;
  switch(dev_state){
    case DEV_NONE: return SERIAL_NOT_POWERED_OR_READY;
    case DEV_SEEN: return SERIAL_POWERED_NOT_READY;
    case DEV_OPEN: return SERIAL_READY;
  }
  return 99;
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

  uint32_t flags;
  usb_host_lib_handle_events(0, &flags);
  usb_host_client_handle_events(client, 0);

  do_cleanup();

  if(pending_addr && !dev && !cleanup_pending){
    uint8_t addr = pending_addr;
    pending_addr = 0;
    dev_state = DEV_SEEN;
    open_device(addr);
  }

  // keep the write chain going if it ever stalled
  if(dev_state == DEV_OPEN && !write_loop_in_progress && chunkbuf_current_size(serial_write_buf)){
    do_usb_write_block(true);
  }

  static uint32_t port_opened_at = 0;
  if(port_opened){
    port_opened_at = time_ms();
    port_opened = false;
  }
  else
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
    port_opened_at = 0;
  }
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

  // nobody to send to: don't build up stale output
  if(!initialised || dev_state != DEV_OPEN) return 0;

  if(!chunkbuf_writable(serial_write_buf, len, delim? NL_DELIM: -1)){
    log_flash(1,0,0); // no room for this size
    return 0;
  }
  chunkbuf_write(serial_write_buf, buf, len, delim? NL_DELIM: -1);

  if(!do_usb_write_block(true)){
    return 0;
  }
  return len;
}









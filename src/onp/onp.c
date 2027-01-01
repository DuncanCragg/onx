
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#if defined(ESP_PLATFORM)
#include <esp_attr.h>
#define ONP_TIMER_IRAM_ATTR IRAM_ATTR
#else
#define ONP_TIMER_IRAM_ATTR
#endif

#include <onx/mem.h>
#include <onx/time.h>
#include <onx/log.h>
#include <onx/serial.h>
#include <onx/radio.h>
#include <onx/ipv6.h>

#include <onn.h>
#include "onp.h"

#define NUM_NO_LOG_STRINGS 5
char* nolog[] = {
 "type: clock",
 "type: motion",
 "type: battery",
 "type: touch",
 "type: light",
};

static void on_connect(char* channel);
static void connect_time_cb(void* channel);
static bool handle_recv(uint16_t len, char* chansub);
static void send(char* chansub);
static void log_sent(char* prefix, uint16_t len, char* chansub);
static void log_recv(char* prefix, uint16_t len, char* chansub, object* o, observe obs);

// -------------------------------------------

extern const char* onp_channels;
extern const char* onp_serial_ttys;
extern const char* onp_ipv6_groups;
extern const char* onp_radio_bands;
extern const bool  onp_log;

// -------------------------------------------

static properties*    serial_pending_obs = 0;
static properties*    serial_pending_obj = 0;
static properties*    radio_pending_obs = 0;
static properties*    radio_pending_obj = 0;
static properties*    ipv6_pending_obs = 0;
static properties*    ipv6_pending_obj = 0;

static properties*    device_to_chansub = 0;
static list*           connected_channels = 0;
static volatile int   num_waiting_on_connect=0;

/* Timer callbacks only increment these counters. The actual list mutation is
   performed by handle_connected() in core 0's normal ONP loop. */
static uint32_t connected_serial_due = 0;
static uint32_t connected_radio_due  = 0;
static uint32_t connected_ipv6_due   = 0;
static uint8_t  connect_serial_token;
static uint8_t  connect_radio_token;
static uint8_t  connect_ipv6_token;
static char     connected_serial_channel[] = "serial";
static char     connected_radio_channel[]  = "radio";
static char     connected_ipv6_channel[]   = "ipv6";

// A policy limit on known peers, independent of dynamic list capacity.
#define MAX_PEERS 32

static void set_chansub_of_device(char* device, char* chansub){
  if(!properties_get(device_to_chansub, device) &&
     properties_size(device_to_chansub) >= MAX_PEERS) return;
  properties_set_ins(device_to_chansub, device, chansub);
}

// REVISIT device<s>?? chansub<s>? do each chansub not #1!
static char* chansub_of_device(char* device){
  list* chansubs = (list*)properties_get(device_to_chansub, device);
  value* chansubval = list_get_n(chansubs, 1);
  return chansubval? value_string(chansubval): "all-all";
}

static bool onp_channel_serial  = false;
static bool onp_channel_radio   = false;
static bool onp_channel_ipv6    = false;
static bool onp_channel_forward = false;

void channel_on_recv(bool connect, char* channel) {
  if(connect) on_connect(channel);
}

#define MAX_OBS_PENDING 32
#define MAX_OBJ_PENDING 32

static list* channels    = 0;
static list* serial_ttys = 0;
static list* ipv6_groups = 0;
static list* radio_bands = 0;

void onp_init() {

  channels    = list_vals_new_from(onp_channels);
  serial_ttys = list_vals_new_from(onp_serial_ttys);
  ipv6_groups = list_vals_new_from(onp_ipv6_groups);
  radio_bands = list_vals_new_from(onp_radio_bands);

  onp_channel_serial = list_vals_has(channels,"serial");
  onp_channel_ipv6   = list_vals_has(channels,"ipv6");
  onp_channel_radio  = list_vals_has(channels,"radio");

  onp_channel_forward = (onp_channel_radio && onp_channel_serial) ||
                        (onp_channel_radio && onp_channel_ipv6  ) ||
                        (list_size(ipv6_groups) >=2);

  if(onp_channel_serial){
    serial_pending_obs = properties_new();
    serial_pending_obj = properties_new();
  }
  if(onp_channel_radio){
    radio_pending_obs = properties_new();
    radio_pending_obj = properties_new();
  }
  if(onp_channel_ipv6){
    ipv6_pending_obs = properties_new();
    ipv6_pending_obj = properties_new();
  }
  device_to_chansub  = properties_new();
  connected_channels = list_new();

  if(onp_channel_serial) serial_init(0,0,channel_on_recv);
  if(onp_channel_radio)  radio_init(     channel_on_recv);
  if(onp_channel_ipv6)   ipv6_init(      channel_on_recv);

  if(onp_channel_serial)  log_write("ONP channel serial\n");
  if(onp_channel_radio)   log_write("ONP channel radio\n");
  if(onp_channel_ipv6)    log_write("ONP channel IPv6\n");
  if(onp_channel_forward) log_write("ONP forwarding, PCR\n");
}

#define RECV_BUFF_SIZE MAX_OBJ_TEXT_LEN
#define SEND_BUFF_SIZE MAX_OBJ_TEXT_LEN

static char recv_buff[RECV_BUFF_SIZE];
static char send_buff[SEND_BUFF_SIZE];

#define BYTES_TO_CHARS_OR_HEX_BUF_LEN 512
static char  bytes_to_chars_or_hex_buf[BYTES_TO_CHARS_OR_HEX_BUF_LEN];

char* bytes_to_chars_or_hex(char* buf){
  uint16_t n=0;
  for(uint16_t i=0; i< BYTES_TO_CHARS_OR_HEX_BUF_LEN; i++){
    char c=buf[i];
    if(c>=' ' && c<=126) n+=snprintf(bytes_to_chars_or_hex_buf+n,BYTES_TO_CHARS_OR_HEX_BUF_LEN-n,"%c",       c);
    else{
      if(c=='\n')          n+=snprintf(bytes_to_chars_or_hex_buf+n,BYTES_TO_CHARS_OR_HEX_BUF_LEN-n,"\n");
      else{
        n+=snprintf(bytes_to_chars_or_hex_buf+n,BYTES_TO_CHARS_OR_HEX_BUF_LEN-n,"<0x%02x>", c);
      }
    }

    if(n>=BYTES_TO_CHARS_OR_HEX_BUF_LEN){
      bytes_to_chars_or_hex_buf[BYTES_TO_CHARS_OR_HEX_BUF_LEN-2]='#';
      bytes_to_chars_or_hex_buf[BYTES_TO_CHARS_OR_HEX_BUF_LEN-1]=0;
  ;   break;
    }
  ; if(c==0) break;
  }
  return bytes_to_chars_or_hex_buf;
}

bool handle_all_recv(){

  bool ka=true;
  uint8_t pkts=0;

  if(onp_channel_serial){
    if(serial_available() >1500) log_write("avail=%d!\n", serial_available());
    while(true){
      int16_t len = serial_read(recv_buff, RECV_BUFF_SIZE);
    ; if(len==0) break;
      pkts++;
      ka = handle_recv(len,"serial") || ka;
    }
  }
  if(onp_channel_radio){
    if(radio_available() >1500) log_write("avail=%d!\n", radio_available());
    while(true){
      int16_t len = radio_read(recv_buff, RECV_BUFF_SIZE);
    ; if(len==0) break;
      if(len<0){
#if defined(BOARD_THAT_LOGS_TO_G2D)
        char* typep = strstr(recv_buff, "type:");
        if(strlen(recv_buff) < 48) log_write("**/%s/\n",           recv_buff);
        else                       log_write("**/%.16s//%.32s/\n", recv_buff, typep? typep: "");
#else
        static uint32_t radio_read_errors=0; radio_read_errors++;
        log_write("\n*** radio_read error: %d %ld { %s }\n\n", len, radio_read_errors,
                                                     bytes_to_chars_or_hex(recv_buff));
#endif
        continue;
      }
      pkts++;
      ka = handle_recv(len,"radio") || ka;
    }
  }
  if(onp_channel_ipv6){
    // REVISIT: iterate ipv6 groups here, but Unix iterated serial ttys within serial_read
    // and doesn't make ONP aware of the sub-channel/chansub of that tty
    for(int i=1; i<=list_size(ipv6_groups); i++){
      char* group = value_string(list_get_n(ipv6_groups, i));
      int16_t len = ipv6_read(group, recv_buff, RECV_BUFF_SIZE);
    ; if(len==0) continue;
      char chansub[256]; snprintf(chansub, 256, "ipv6-%s", group);
      ka = handle_recv(len,chansub) || ka;
    }
  }
  if(pkts>15) log_write("onp_loop pkts=%d\n", pkts);
  return ka;
}

static void collect_connected_channel_events(uint32_t* due, char* channel){
  uint32_t count = __atomic_exchange_n(due, 0u, __ATOMIC_ACQ_REL);
  while(count){
    if(!list_add(connected_channels, channel)){
      __atomic_fetch_add(due, count, __ATOMIC_RELEASE);
      return;
    }
    count--;
  }
}

bool handle_connected(){

  /* This runs from onp_loop() on core 0, not from the timer ISR. */
  collect_connected_channel_events(&connected_serial_due, connected_serial_channel);
  collect_connected_channel_events(&connected_radio_due,  connected_radio_channel);
  collect_connected_channel_events(&connected_ipv6_due,   connected_ipv6_channel);

  if(!list_size(connected_channels)) return num_waiting_on_connect > 0;
  object_to_text(onn_device_object, send_buff,SEND_BUFF_SIZE, OBJECT_TO_TEXT_NETWORK);
  for(int n=1; n<=list_size(connected_channels); n++){
    char* channel = list_get_n(connected_channels, n);
    log_write("connected: %s %d\n", channel, num_waiting_on_connect);
    send(channel);
    num_waiting_on_connect--;
  }
  list_clear(connected_channels, false);
  return num_waiting_on_connect > 0;
}

bool send_pending_obs(properties* pending_obs, uint8_t max_num, uint16_t shell_interval, uint16_t interval){
  uint16_t num_sent=0;
  for(uint16_t i=1; num_sent < max_num && i <= properties_size(pending_obs); i++){

    char* uid  = properties_key_n(pending_obs,i);
    list* cslo = properties_get_n(pending_obs,i);

    int64_t ct = time_ms();
    int64_t* last_observe = list_get_n(cslo,2);
  ; if(*last_observe < 0) continue;
  ; if(*last_observe > 0 && ct < (*last_observe + (is_shell(uid)? shell_interval: interval))) continue;
    *last_observe = - (ct + 1);

    char* chansub = list_get_n(cslo,1);
    observe_uid_to_text(uid, send_buff, SEND_BUFF_SIZE);

    send(chansub);
    num_sent++;
  }
  return num_sent > 0;
}

bool send_pending_obj(properties* pending_obj, uint8_t max_num){
  uint16_t num_sent=0;
  while(num_sent < max_num && properties_size(pending_obj)){
    char* uid     = properties_key_n(pending_obj,1);
    char* chansub = properties_get_n(pending_obj,1);
    object_uid_to_text(uid, send_buff, SEND_BUFF_SIZE, OBJECT_TO_TEXT_NETWORK);
    send(chansub);
    num_sent++;
    properties_del_n(pending_obj,1);
  }
  return num_sent > 0;
}

static uint32_t serial_lt = 0;
static uint32_t radio_lt = 0;
static uint32_t ipv6_lt = 0;

#define SERIAL_SEND_INTERVAL 5
#define RADIO_SEND_INTERVAL  5
#define IPV6_SEND_INTERVAL   1

bool handle_all_send(){
  uint32_t ct = time_ms();
  bool ka=false;
  if(onp_channel_serial && ct > serial_lt + SERIAL_SEND_INTERVAL){
    serial_lt = ct;
    send_pending_obs(serial_pending_obs, 20, 2000, 8000);
    send_pending_obj(serial_pending_obj, 20);
  }
  if(onp_channel_radio && ct > radio_lt + RADIO_SEND_INTERVAL){
    radio_lt = ct;
    send_pending_obs(radio_pending_obs, 20, 2000, 8000);
    send_pending_obj(radio_pending_obj, 20);
  }
  if(onp_channel_ipv6 && ct > ipv6_lt + IPV6_SEND_INTERVAL){
    ipv6_lt = ct;
    send_pending_obs(ipv6_pending_obs, 20, 2000, 8000);
    send_pending_obj(ipv6_pending_obj, 20);
  }
  return ka;
}

bool onp_loop() {

  serial_loop();
  radio_loop();

  bool ka=false;

  ka = handle_all_recv()  || ka;
  ka = handle_connected() || ka;
  ka = handle_all_send()  || ka;

  return ka;
}

#define CONNECT_DELAY_MS 1000

void on_connect(char* channel) {
  void* token = 0;
  if(!strcmp(channel, "serial")) token = &connect_serial_token;
  if(!strcmp(channel, "radio"))  token = &connect_radio_token;
  if(!strcmp(channel, "ipv6"))   token = &connect_ipv6_token;
  if(!token){
    log_write("ONP unknown connection channel: %s\n", channel);
    return;
  }
  time_once(connect_time_cb, token, CONNECT_DELAY_MS);
  num_waiting_on_connect++;
  log_write("%s%son_connect(%s) %d\n",
             onn_test_uid_prefix? onn_test_uid_prefix: "",
             onn_test_uid_prefix? " ":             "",
             channel,
             num_waiting_on_connect);
}

static void ONP_TIMER_IRAM_ATTR connect_time_cb(void* token) {
  if(token == &connect_serial_token){
    __atomic_fetch_add(&connected_serial_due, 1u, __ATOMIC_RELAXED);
  }
  else{
    if(token == &connect_radio_token){
      __atomic_fetch_add(&connected_radio_due, 1u, __ATOMIC_RELAXED);
    }
    else{
      if(token == &connect_ipv6_token){
        __atomic_fetch_add(&connected_ipv6_due, 1u, __ATOMIC_RELAXED);
      }
    }
  }
}

static bool recv_observe(uint16_t len, char* chansub){

  observe obs = observe_from_text(recv_buff);

  if(!obs.uid) return false;
  if(!strcmp(obs.uid, ONN_LOCAL_ROOT_UID)){
    mem_freestr(obs.uid);
    mem_freestr(obs.dev);
    return false;
  }

  log_recv("ONP recv", len, chansub, 0, obs);

  set_chansub_of_device(obs.dev, chansub);

  onn_recv_observe(obs);

  return true;
}

// REVISIT Device<s> above and below!?

static bool recv_object(uint16_t len, char* chansub){

  object* n=object_from_text(recv_buff, true); if(!n) return false;

  char* uid = object_property(n, "UID");     if(!uid){ object_free(n); return false; }
  char* dev = object_property(n, "Devices"); if(!dev){ object_free(n); return false; }
  if(object_property_is(n, "UID", ONN_LOCAL_ROOT_UID)){        object_free(n); return false; }

  log_recv("ONP recv", len, chansub, n, (observe){0,0});

  if(object_property_is(onn_device_object, "UID", dev)){
    // log_write("Rejecting own device, UID: %s\n", dev);
    object_free(n);
    return false;
  }
  if(is_local(uid)){
    // log_write("Rejecting own object, UID: %s\n", uid);
    object_free(n);
    return false;
  }

  set_chansub_of_device(dev, chansub);

  onn_recv_object(n);

  return true;
}

static bool handle_recv(uint16_t len, char* chansub) {

  if(len>=5 && !strncmp(recv_buff,"OBS: ",5)) return recv_observe(len, chansub);
  if(len>=5 && !strncmp(recv_buff,"UID: ",5)) return recv_object( len, chansub);

  if(log_to_std && !strncmp(chansub, "serial", 6)){
    if(len > 1 && recv_buff[0] == '#'){
      log_char_recvd(recv_buff[1]);
      return true;
    }
  }

  log_recv(">>>>>>>>", len, chansub, 0, (observe){0,0});
  return false;
}

char* get_channel_all(char* channel){
  if(!strcmp(channel, "serial")) return "serial-all";
  if(!strcmp(channel, "radio" )) return "radio-all";
  if(!strcmp(channel, "ipv6"  )) return "ipv6-all";
  return "all-all";
}

void set_pending_obs(char* channel, properties* pending_obs, char* uid, char* chansub){

  bool prefix_of_chansub_is_channel = !strncmp(chansub, channel, strlen(channel));
  bool prefix_of_chansub_is_all     = !strncmp(chansub, "all-", 4);

  if(!(prefix_of_chansub_is_channel || prefix_of_chansub_is_all)) return;

  char* channel_all = get_channel_all(channel);

  if(prefix_of_chansub_is_all) chansub = channel_all;

  list* cslo=properties_get(pending_obs, uid);

  if(!cslo){
    if(properties_size(pending_obs) >= MAX_OBS_PENDING) return;
    int64_t* lo = mem_alloc(sizeof(int64_t));
    cslo = list_new_from(chansub, lo);
    properties_set(pending_obs, uid, cslo);
    return;
  }
  char*    cs = list_get_n(cslo,1);
  int64_t* lo = list_get_n(cslo,2);

  if(*lo < 0) *lo = -(*lo);  // REVISIT: struct obs_info { last_observe, bool pending }

  if(!strcmp(cs, chansub    )) return;
  if(!strcmp(cs, channel_all)) return; // will end up being channel all eventually

  list_free(cslo, false);
  list* cslo2 = list_new_from(channel_all, lo);
  properties_set(pending_obs, uid, cslo2);
}

void set_pending_obj(char* channel, properties* pending_obj, char* uid, char* chansub){

  bool prefix_of_chansub_is_channel = !strncmp(chansub, channel, strlen(channel));
  bool prefix_of_chansub_is_all     = !strncmp(chansub, "all-", 4);

  if(!(prefix_of_chansub_is_channel || prefix_of_chansub_is_all)) return;

  char* channel_all = get_channel_all(channel);

  if(prefix_of_chansub_is_all) chansub = channel_all;

  char* cs=properties_get(pending_obj, uid);

  if(!cs){
    if(properties_size(pending_obj) >= MAX_OBJ_PENDING) return;
    properties_set(pending_obj, uid, chansub);
    return;
  }
  if(!strcmp(cs, chansub    )) return;
  if(!strcmp(cs, channel_all)) return;

  properties_set(pending_obj, uid, channel_all);
}

void onp_send_observe(char* uid, char* device) {
  if(!uid || !strcmp(uid, ONN_LOCAL_ROOT_UID)) return;
  char* chansub = chansub_of_device(device);
  if(onp_channel_serial) set_pending_obs("serial", serial_pending_obs, uid, chansub);
  if(onp_channel_radio)  set_pending_obs("radio",  radio_pending_obs,  uid, chansub);
  if(onp_channel_ipv6)   set_pending_obs("ipv6",   ipv6_pending_obs,   uid, chansub);
}

// REVISIT device<s>?? and send for each chansub in above and below
void onp_send_object(char* uid, char* device) {
  if(!uid || !strcmp(uid, ONN_LOCAL_ROOT_UID)) return;
  if(!onp_channel_forward && !is_local(uid)) return;
  char* chansub = chansub_of_device(device);
  if(onp_channel_serial) set_pending_obj("serial", serial_pending_obj, uid, chansub);
  if(onp_channel_radio)  set_pending_obj("radio",  radio_pending_obj,  uid, chansub);
  if(onp_channel_ipv6)   set_pending_obj("ipv6",   ipv6_pending_obj,   uid, chansub);
}

void send(char* chansub){ // return false if *_write() couldn't fit data in, etc
  if(onp_channel_serial){
    if(!strncmp(chansub, "serial", 6)){
      char* tty = strlen(chansub) > 6? chansub + 7: "all";
      uint16_t len = serial_write(tty, send_buff, strlen(send_buff));
      log_sent("ONP sent",len,chansub);
    }
  }
  if(onp_channel_radio){
    if(!strncmp(chansub, "radio", 5)){
      char* band = strlen(chansub) > 5? chansub + 6: "all";
      uint16_t len = radio_write(band, send_buff, strlen(send_buff));
      log_sent("ONP sent",len,chansub);
    }
  }
  if(onp_channel_ipv6){
    if(!strncmp(chansub, "ipv6", 4)){
      char* group = strlen(chansub) > 4? chansub + 5: "all";
      uint16_t len = ipv6_write(group, send_buff, strlen(send_buff));
      log_sent("ONP sent",len,chansub);
    }
  }
}

void log_sent(char* prefix, uint16_t len, char* chansub) {
  if(!onp_log) return;
  if(log_to_g2d){
    if(len>=5 && !strncmp(send_buff,"OBS: ",5)){
      log_write("[%s]%d\n", send_buff, len);
    }
    else{
      if(len>=5 && !strncmp(send_buff,"UID: ",5)){
        char* typep=strstr(send_buff, "type:"); if(!typep) return;
        log_write("[%.60s]%d\n", typep, len);
      }
    }
  }
  else{
    for(uint8_t i = 0; i < NUM_NO_LOG_STRINGS; i++) if(strstr(send_buff, nolog[i])) return;
    log_write("%ld %s '%s'", (uint32_t)time_ms(), prefix, send_buff);
    if(chansub) log_write(" to chansub %s ", chansub);
    log_write(" (%d bytes)\n", len);
  }
}

void log_recv(char* prefix, uint16_t len, char* chansub, object* o, observe obs) {
  if(!onp_log) return;
  if(log_to_g2d){
    char type_values[128];
    if(o){
      char* types=object_property_values_into(o,"type",type_values,sizeof(type_values));
      log_write("U:%s\n",types? types: "");
    }
    if(obs.uid) log_write("O:%s\n", obs.uid);
  }
  else{
    for(uint8_t i = 0; i < NUM_NO_LOG_STRINGS; i++) if(strstr(recv_buff, nolog[i])) return;
    log_write("%ld %s '%s'", (uint32_t)time_ms(), prefix, recv_buff);
    if(chansub) log_write(" from chansub %s ", chansub);
    log_write(" (%d bytes)\n", len);
  }
}

// -----------------------------------------------------------------------


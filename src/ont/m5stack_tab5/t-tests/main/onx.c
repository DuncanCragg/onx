
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sync-and-mem.h>

#include <onx/time.h>
#include <onx/boot.h>
#include <onx/log.h>
#include <onx/mem.h>
#include <onx/gpio.h>
#include <onx/user-in.h>

#include <lib/chunkbuf.h>
#include <lib/colours.h>

#include <onn.h>

#include <lib/items.h>
#include <lib/tests.h>

// -----------------------------------------------------

const uint8_t  psram_clock_divider = 3;

const bool log_to_std = true;
const bool log_to_g2d = false;
const bool log_to_rtt = false;
const bool log_to_led = false;

const bool  onp_log         = false;
const char* onp_channels    = 0;
const char* onp_serial_ttys = 0;
const char* onp_ipv6_groups = 0;
const char* onp_radio_bands = 0;

const char*   onn_test_uid_prefix = "test";
const bool    onn_test_clear_db   =  true;

const uint16_t onn_database_storage_sector_size  = 4096;
const uint16_t onn_database_storage_sector_count =    4;

// -----------------------------------------------------

extern void run_value_tests();
extern void run_list_tests();
extern void run_properties_tests();

extern void run_database_tests();
extern void run_colour_tests();
extern void run_actual_leds(bool run_matrix);
extern void run_chunkbuf_tests();
extern void run_evaluate_edit_rule_tests();

extern void run_onn_tests();

void run_tests() {

  log_write("----------------- Tests ------------------------\n");

  run_value_tests();
  run_list_tests();
  run_properties_tests();

  run_database_tests();
  run_chunkbuf_tests();

  run_onn_tests();
  run_evaluate_edit_rule_tests();

  tests_assert_summary();
}

// -----------------------------------------------------

static volatile char* tick_cb_arg = 0;
static volatile char* once_cb_arg = 0;

static volatile _Atomic uint32_t num_tick=0;
static volatile _Atomic uint32_t num_once=0;

static void IRAM_ATTR tick_cb(void* arg){
  tick_cb_arg = (char*)arg;
  atomic_fetch_add_explicit(&num_tick, 1, memory_order_relaxed);
}

static void IRAM_ATTR once_cb(void* arg){
  once_cb_arg = (char*)arg;
  atomic_fetch_add_explicit(&num_once, 1, memory_order_relaxed);
}

// -----------------------------------------------------

static volatile char char_recvd = 0;

void char_received(char ch){
  char_recvd = ch;
}

void user_in_cb(){
  user_in_state_show();
}

void startup_core0_init(){

  log_write("core %ld init\n", boot_core_id());

  log_set_usb_cb(char_received);

  user_in_init(user_in_cb);

  time_tick(tick_cb, "core-0-banana",  850);
  time_once(once_cb, "core-0-mango!", 2500);

  log_write("---------- tests --------------------\n");
  log_flash(1,0,0);
}

// -----------------------------------------------------

void startup_core0_loop(){

  static uint32_t num_tick_seen = 0;
  static uint32_t num_once_seen = 0;

  if(num_tick != num_tick_seen && num_tick < 8){
    log_write("tick_cb #%ld \"%s\"\n", num_tick, tick_cb_arg);
    num_tick_seen = num_tick;
  }
  if(num_once != num_once_seen){
    log_write("once_cb #%ld \"%s\"\n", num_once, once_cb_arg);
    num_once_seen = num_once;
  }

  static uint32_t disconn=0; if(!log_connected()) disconn++;

  if(char_recvd){
    log_write(">%c<----------\n", char_recvd);
    if(char_recvd=='t') run_tests();
    if(char_recvd=='l') run_colour_tests();
    // ------ same as log.c ------------
    if(char_recvd=='u') log_user_key_cb();
    if(char_recvd=='d') log_write("%ld\n", disconn);
    if(char_recvd=='c') onn_show_cache();
    if(char_recvd=='n') onn_show_notify();
    if(char_recvd=='v') value_dump_small();
    if(char_recvd=='V') value_dump();
    if(char_recvd=='f') onn_persist_show();
    if(char_recvd=='F') onn_persist_wipe();
    if(char_recvd=='m') mem_show_allocated(true);
    if(char_recvd=='e') log_write("epoch time: %llds\n", time_es());
//  if(char_recvd=='p') gpio_show_power_status(); // PORT
    if(char_recvd=='r') boot_reset(false);
    if(char_recvd=='b') boot_reset(true);
    if(char_recvd=='*') log_flash(1,1,1);
    if(char_recvd=='h') log_write("t.ests, co.l.our | u.ser key, d.isconnections, object c.ache, n.otifies, Vv.alues, f.lash, F.ormat, m.em, e.poch, p.ower, r.eset, b.ootloader\n");
    char_recvd=0;
  }
}

void startup_core1_init(){
  log_write("core %ld init, starting tickers\n", boot_core_id());
  time_tick(tick_cb, "core-1-banana", 1000);
  time_once(once_cb, "core-1-mango!", 2800);
}

void startup_core1_loop(){ }

// -----------------------------------------------------


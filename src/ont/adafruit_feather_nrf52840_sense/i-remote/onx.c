
#include <boards.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <onx/time.h>
#include <onx/log.h>
#include <onx/mem.h>
#include <onx/gpio.h>

#include <onn.h>
#include <onr.h>
#include <ont.h>

#include <lib/items.h>

#include <io-evaluators.h>

// -----------------------------------------------------

const bool log_to_std = true;
const bool log_to_g2d = false;
const bool log_to_rtt = false;
const bool log_to_led = true;

const bool  onp_log         = false;
const char* onp_channels    = "radio";
const char* onp_serial_ttys = 0;
const char* onp_ipv6_groups = 0;
const char* onp_radio_bands = 0;

const char*    onn_test_uid_prefix = "remote";
const bool     onn_test_clear_db   =  false;

const uint16_t onn_database_storage_sector_size  = 4096;
const uint16_t onn_database_storage_sector_count =  512; // 2Mb

// -----------------------------------------------------

object* battery;
object* bcs; // Brightness/Colour/Softness (HSV)
object* gamepad;

static char* batteryuid;
static char* bcsuid;
static char* gamepaduid;

static void poll_input_evaluators(void*){
  onn_run_evaluators(batteryuid, 0);
  onn_run_evaluators(gamepaduid, 0);
}

// -----------------------------------------------------

void set_up_gpio(){

  gpio_init();
}

// -----------------------------------------------------

void startup_core0_init(){

  log_write("---------- Remote --------------------\n");

  log_flash(1,0,0);

  set_up_gpio();

  remote_io_evaluators_init();

  onn_set_evaluators("eval_battery", evaluate_battery_in, 0);
  onn_set_evaluators("eval_bcs",     evaluate_bcs_logic, 0);
  onn_set_evaluators("eval_gamepad", evaluate_gamepad_in, 0);

  object* uid_0=onn_get_from_cache("uid-0");
  bool new_device_graph=!uid_0;
  if(!uid_0){

    battery=object_new(0, "eval_battery", "battery",  4);
    bcs    =object_new(0, "eval_bcs",     "bcs",     10);
    gamepad=object_new(0, "eval_gamepad", "gamepad", 10);

    batteryuid =object_property(battery, "UID");
    bcsuid     =object_property(bcs, "UID");
    gamepaduid =object_property(gamepad, "UID");


    object_property_set(bcs, "brightness", " 63");
    object_property_set(bcs, "colour",     "171");
    object_property_set(bcs, "softness",     "0");
    object_property_set(bcs, "gamepad", gamepaduid);

    object_property_set(onn_device_object, "name", "Remote");
    object_property_add(onn_device_object, "io", batteryuid);
    object_property_add(onn_device_object, "io", bcsuid);
    object_property_add(onn_device_object, "io", gamepaduid);

    uid_0=object_new("uid-0", 0, "config", 10);
    object_property_set(uid_0, "battery", batteryuid);
    object_property_set(uid_0, "bcs",     bcsuid);
    object_property_set(uid_0, "gamepad", gamepaduid);

    /* Restored objects are already live; activate only this new graph. */
    object_activate(battery);
    object_activate(bcs);
    object_activate(gamepad);
    object_activate(uid_0);

  } else {

    batteryuid = object_property(uid_0, "battery");
    bcsuid     = object_property(uid_0, "bcs");
    gamepaduid = object_property(uid_0, "gamepad");

    battery = onn_get_from_cache(batteryuid);
    bcs     = onn_get_from_cache(bcsuid);
    gamepad = onn_get_from_cache(gamepaduid);
  }

  /* device_init() creates this object afresh on every boot. */
  object_activate(onn_device_object);

  time_tick(poll_input_evaluators, 0, 50);
  if(!new_device_graph) onn_run_evaluators(bcsuid, 0);
}

void startup_core0_loop(){
}

void startup_core1_init(){ }
void startup_core1_loop(){ }

// -----------------------------------------------------


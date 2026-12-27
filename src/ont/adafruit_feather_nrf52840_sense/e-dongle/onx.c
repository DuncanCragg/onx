
#include <onx/time.h>
#include <onx/random.h>
#include <onx/log.h>
#include <onx/serial.h>

#include <onn.h>

const bool log_to_std = true;
const bool log_to_g2d = false;
const bool log_to_rtt = false;
const bool log_to_led = false;

const bool  onp_log         = false;
const char* onp_channels    = "radio serial";
const char* onp_serial_ttys = 0;
const char* onp_ipv6_groups = 0;
const char* onp_radio_bands = 0;

const char*    onn_test_uid_prefix = "pcr-";
const bool     onn_test_clear_db    = false;

const uint16_t onn_database_storage_sector_size  = 4096;
const uint16_t onn_database_storage_sector_count =  512; // 2Mb

void startup_core0_init(){
  log_write("\n------ PCR e-dongle -----\n");
  if(!object_is_live(onn_device_object)){
    object_property_set(onn_device_object, "name", "Ada dongle");
    object_activate(onn_device_object);
  }
}

void startup_core0_loop(){
}

// --------------------------------------------------------------------



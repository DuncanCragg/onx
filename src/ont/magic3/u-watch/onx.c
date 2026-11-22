
#include <stdint.h>
#include <stdbool.h>

// -----------------------------------------------------

const bool log_to_std = false;
const bool log_to_g2d = false;
const bool log_to_rtt = true;
const bool log_to_led = false;

const bool  onp_log         = false;
const char* onp_channels    = "radio";
const char* onp_serial_ttys = 0;
const char* onp_ipv6_groups = 0;
const char* onp_radio_bands = 0;

const char*    onn_test_uid_prefix = "magic";
const bool     onn_test_clear_db   =  false;

const uint16_t onn_database_storage_sector_size  = 4096;
const uint16_t onn_database_storage_sector_count =  512; // 2Mb

// -----------------------------------------------------


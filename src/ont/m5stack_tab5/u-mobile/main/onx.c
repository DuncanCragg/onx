
#include <stdint.h>
#include <stdbool.h>

// -----------------------------------------------------

const bool log_to_std = true;
const bool log_to_g2d = false;
const bool log_to_rtt = false;
const bool log_to_led = false;

const bool  onp_log         = false;
const char* onp_channels    = "serial";
const char* onp_serial_ttys = 0;
const char* onp_ipv6_groups = 0;
const char* onp_radio_bands = 0;

const char*    onn_test_uid_prefix = "tab5";
const bool     onn_test_clear_db   =  false;

const uint16_t onn_database_storage_sector_size  = 4096;                          /*
const uint16_t onn_database_storage_sector_count = 3800; // 14.84375 Mb out of 16  */
const uint16_t onn_database_storage_sector_count =  384; //  1.50000 Mb out of 16

// -----------------------------------------------------

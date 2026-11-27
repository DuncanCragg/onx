
#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <inttypes.h>

#include <stdatomic.h>

#include <sdkconfig.h>
#include <soc/soc_caps.h>
#include <esp_rom_sys.h>
#include <esp_timer.h>

#include <esp_private/startup_internal.h>
#include <esp_private/periph_ctrl.h>
#include <esp_private/esp_clk_tree_common.h>

#include <esp_bit_defs.h>
#include <esp_check.h>
#include <esp_psram.h>
#include <esp_heap_caps_init.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_ldo_regulator.h>
#include <esp_clk_tree.h>
#include <esp_pm.h>
#include <esp_log.h>

#include <onx/log.h>

#include "sync-and-mem.h"

// utils for synchronising across cores ------------------------------------

void signal_flag(_Atomic uint32_t* flag){
  atomic_store_explicit(flag, 1, memory_order_release);
}

bool wait_4_flag(_Atomic uint32_t* flag, char* what, uint64_t wait_time){

  int64_t time_start = esp_timer_get_time();
  int64_t deadline   = time_start + (int64_t)wait_time;

  bool ready = true;
  while(!atomic_load_explicit(flag, memory_order_acquire)){
    if(esp_timer_get_time() > deadline){
      ready = false;
  ;   break;
    }
    esp_rom_delay_us(100);
  }

  log_write("wait for %s: %s - waited %lldus\n", what, ready? "ready": "NOT READY!",
                                                (esp_timer_get_time() - time_start));
  return ready;
}



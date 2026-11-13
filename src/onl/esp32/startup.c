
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

#include <onx/boot.h>
#include <onx/random.h>
#include <onx/time.h>
#include <onx/log.h>
#include <onx/gpio.h>
#include <onx/startup.h>
#include <onx/psram.h>

#include "stack_painting.h"

#include <onn.h>

#ifndef DO_STACK_PROBE
#define NO_STACK_PROBE // DO_STACK_PROBE
#endif

void esp_crosscore_int_init(void);

void app_main(void){ while(1); }


// Synchronising the two cores ------------------------------------

#define LOG_INIT_WAIT_TIME (2 * 1000 * 1000)

static _Atomic uint32_t log_ready __attribute__((aligned(64)));

static void signal_log_ready(){
  atomic_store_explicit(&log_ready, 1, memory_order_release);
}

static bool wait_for_log_ready(uint64_t log_init_wait_time){

  int64_t time_start = esp_timer_get_time();
  int64_t log_ready_deadline = time_start + (int64_t)log_init_wait_time;

  bool log_now_ready = true;
  while(!atomic_load_explicit(&log_ready, memory_order_acquire)){
    if(esp_timer_get_time() > log_ready_deadline){
      log_now_ready = false;
  ;   break;
    }
    esp_rom_delay_us(100);
  }
  // if log isn't ready, maybe it'll get there, so still use log_write:
  log_write("%s - waited %lldus\n", log_now_ready? "log ready": "log not ready!",
                                    (esp_timer_get_time() - time_start));
  return log_now_ready;
}

// ----------------------------------------------------------------

/* priority 1000 means it's the last in the list
   $esp/components/esp_system/system_init_fn.txt
*/
ESP_SYSTEM_INIT_FN(onx_startup_core_0, SECONDARY, BIT(0), 1000){

#ifdef DO_STACK_PROBE
  stack_probe_init(0);
#endif

  esp_crosscore_int_init();

  boot_init();

  time_init();

  log_init();

  signal_log_ready();

  log_write("=============================== core 0 start ===============================\n");

  random_init();

  onn_init();

  startup_core0_init();

  while(1){
    if(!onn_loop()){       // REVISIT: time onn_loop()
      // time_delay_ms(5); // REVISIT
    }
    startup_core0_loop();

#ifdef DO_STACK_PROBE
    stack_probe_report_every(2000);
#endif
  }
  return 0;
}

ESP_SYSTEM_INIT_FN(onx_startup_core_1, SECONDARY, BIT(1), 1000){

#ifdef DO_STACK_PROBE
  stack_probe_init(1);
#endif

  wait_for_log_ready(LOG_INIT_WAIT_TIME);

  time_delay_ms(10); // or actually do locking properly in log_

  log_write("------------------------------- core 1 start -------------------------------\n");

  esp_crosscore_int_init();

  startup_core1_init();

  while(1){
    startup_core1_loop();
  }
  return 0;
}

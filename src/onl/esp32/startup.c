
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

#include "sync-and-mem.h"
#include "stack_painting.h"

#include <onx/boot.h>
#include <onx/random.h>
#include <onx/time.h>
#include <onx/mem.h>
#include <onx/log.h>
#include <onx/gpio.h>
#include <onx/startup.h>
#include <onx/psram.h>

#include <onn.h>

#ifndef DO_STACK_PROBE
#define NO_STACK_PROBE // DO_STACK_PROBE
#endif

void esp_crosscore_int_init(void);

void app_main(void){ while(1); }

#define CORE_SYNC_WAIT_US (2 * 1000 * 1000)

static _Atomic uint32_t core0_ready  __attribute__((aligned(64)));
static _Atomic uint32_t core1_ready  __attribute__((aligned(64)));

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

  esp_err_t r = heap_caps_add_region(0x4FF59BC0, 0x4FFA0000 - 128);
  log_write("heap_caps_add_region(0x4FF59BC0, 0x4FFA0000 - 128): %s\n", esp_err_to_name(r));

  mem_show_all_region_stats("once logging is up");

//register uintptr_t sp asm("sp");
//uint8_t testme = 0;
//log_write("core 0 sp=%p testme=%p\n", sp, &testme);

  /* core 1's sp is 0x4ff3ef40, which is 0x4B0 below the region end, so its
   * stack is only about 1.2 KB deep from the top of the 18 KiB region at most.
   * If either core ever needs a much deeper stack, it would grow downward toward
   * 4FF3AFC0, and you have only ~18 KiB shared between both cores. */

  log_write("=============================== core 0 start ===============================\n");

  random_init();

  signal_flag(&core0_ready);

  // core 1 must be ready for crosscore interrupts for flash work in onn_init()
  wait_4_flag(&core1_ready, "core 1 to reach main loop", CORE_SYNC_WAIT_US);

  onn_init();

  startup_core0_init();

  mem_show_all_region_stats("prior to loop");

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

  esp_crosscore_int_init();

  wait_4_flag(&core0_ready, "core 0 to init everything", CORE_SYNC_WAIT_US);

//register uintptr_t sp asm("sp");
//uint8_t testme = 0;
//log_write("core 1 sp=%p testme=%p\n", sp, &testme);

  log_write("------------------------------- core 1 start -------------------------------\n");

  startup_core1_init();

  signal_flag(&core1_ready);

  while(1){

    startup_core1_loop();
  }
  return 0;
}


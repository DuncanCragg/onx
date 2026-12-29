
#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <inttypes.h>

#include <onx/boot.h>
#include <onx/random.h>
#include <onx/time.h>
#include <onx/mem.h>
#include <onx/log.h>
#include <onx/gpio.h>
#include <onx/serial.h>
#include <onx/startup.h>
#include <onx/psram.h>

#include <onn.h>

extern char BUILD_TIMESTAMP __attribute__((weak));

#ifndef DO_MEM_REPORTS_EVERY
#define NO_MEM_REPORTS_EVERY 2000 // DO_MEM_REPORTS_EVERY
#endif

int main() {

  mem_init();

  // boot_init(); // watchdog!

  uint32_t built=(uint32_t)&BUILD_TIMESTAMP;
  time_init_set(built? built+4: 0);

  log_init();

  log_write("=============================== core 0 start ===============================\n");

  random_init();

  onn_init();

  startup_core0_init();

  while(1){
    if(!onn_loop()){     // REVISIT: time onn_loop()
    // time_delay_ms(5); // REVISIT
    }
    startup_core0_loop();

#ifdef DO_MEM_REPORTS_EVERY
    mem_report_every(DO_MEM_REPORTS_EVERY);
#endif
  }
}



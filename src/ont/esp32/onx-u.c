
#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <inttypes.h>

#include <hal/cache_ll.h>
#include <hal/cache_hal.h>

#include <esp_cache.h>
#include <esp_heap_caps_init.h>
#include <esp_heap_caps.h>

#include <onx/time.h>
#include <onx/gpio.h>
#include <onx/log.h>
#include <onx/dsi.h>

extern void onx_u_init();
extern void onx_u_loop();

void log_user_key_cb(){
}

IRAM_ATTR void startup_core0_init(){

  gpio_init(); // ? REVISIT

  dsi_init();

  onx_u_init();
}

IRAM_ATTR void startup_core0_loop(){

  dsi_loop();

  onx_u_loop();
}

IRAM_ATTR void startup_core1_init(){}
IRAM_ATTR void startup_core1_loop(){}





















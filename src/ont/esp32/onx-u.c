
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

bool face_on = false;

void log_user_key_cb(){
  face_on = !face_on;
}

extern void onx_u_init();
extern void onx_u_loop();

IRAM_ATTR void startup_core0_init(){ onx_u_init(); }
IRAM_ATTR void startup_core0_loop(){ onx_u_loop(); }
IRAM_ATTR void startup_core1_init(){}
IRAM_ATTR void startup_core1_loop(){}





















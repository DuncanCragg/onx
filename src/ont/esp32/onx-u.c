
#include <string.h>
#include <stdlib.h>
#include <inttypes.h>

#include <esp_heap_caps.h>

#include <onx/time.h>
#include <onx/log.h>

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





















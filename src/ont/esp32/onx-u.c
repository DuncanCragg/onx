
#include <string.h>
#include <stdlib.h>
#include <inttypes.h>

#include <esp_attr.h>

#include <onx/time.h>
#include <onx/log.h>

#include <onn.h>

#include <user/user-2d.h>
#include <onx-u.h>

#include <g2d.h>
#include <g3d.h>

volatile bool button_pressed=false;

#ifdef DO_G3D
void log_user_key_cb(){
  face_on = !face_on;
}
#endif

IRAM_ATTR void startup_core0_init(){ onx_u_init(); }
IRAM_ATTR void startup_core0_loop(){ onx_u_loop(); }
IRAM_ATTR void startup_core1_init(){}
IRAM_ATTR void startup_core1_loop(){}





















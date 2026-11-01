
#include <string.h>
#include <stdlib.h>
#include <inttypes.h>

#include <esp_heap_caps.h>

#include <onx/time.h>
#include <onx/log.h>
#include <onx/user-in.h>

#include <onn.h>

#include <user-2d.h>

#include <g2d.h>
#include <g3d.h>

bool face_on = false;

void log_user_key_cb(){
  face_on = !face_on;
}

extern char* touchuid;
extern char* buttonuid;
extern char* useruid;

static void user_in_cb() {

  static int16_t screen_touch_x=0; if(user_in.touched) screen_touch_x=((int16_t)user_in.touch_x);
  static int16_t screen_touch_y=0; if(user_in.touched) screen_touch_y=((int16_t)user_in.touch_y);

  if(screen_touch_x<0) screen_touch_x=0; if(screen_touch_x>G2D_WIDTH)  screen_touch_x=G2D_WIDTH;
  if(screen_touch_y<0) screen_touch_y=0; if(screen_touch_y>G2D_HEIGHT) screen_touch_y=G2D_HEIGHT;

  uint16_t g2d_touch_x;
  uint16_t g2d_touch_y;

  bool ui_touch_event;

  if(face_on){

    g2d_touch_x = screen_touch_x;
    g2d_touch_y = screen_touch_y;

    ui_touch_event = true;

  } else {

    g3d_pick_result pr;
    /* int obj = */ g3d_pick(screen_touch_x, screen_touch_y, &pr);

    ui_touch_event = pr.ui;

    if(ui_touch_event){
      g2d_touch_x = (uint16_t)(pr.u * G2D_WIDTH);
      g2d_touch_y = (uint16_t)(pr.v * G2D_HEIGHT);
    }
  }

  if(ui_touch_event){
    static bool pending_untouch=false;
    if(user_in.touched){
      g2d_touch_event(true, g2d_touch_x, g2d_touch_y);
      pending_untouch = true;
    }
    else
    if(pending_untouch){ // you can get >1 touch up event so reduce to just one
      g2d_touch_event(false, g2d_touch_x, g2d_touch_y);
      pending_untouch=false;
    }
  }

  onn_run_evaluators(touchuid, 0); // REVISIT: don't use global user_in

  // Simulate physical back button with bottom-left of screen
  if(user_in.touched && !button_pressed){
    #define BACK_BUTTON_SIZE 200                            // SCREEN_HEIGHT not width!
    if(user_in.touch_x < BACK_BUTTON_SIZE && user_in.touch_y > SCREEN_WIDTH - BACK_BUTTON_SIZE){
      button_pressed=true;
      onn_run_evaluators(buttonuid, (void*)button_pressed);
      onn_run_evaluators(useruid, (void*)USER_EVENT_BUTTON);
    }
  }
  else
  if(!user_in.touched && button_pressed){
    button_pressed = false;
    onn_run_evaluators(buttonuid, (void*)button_pressed);
    onn_run_evaluators(useruid, (void*)USER_EVENT_BUTTON);
  }
}

extern void onx_u_init();
extern void onx_u_loop();

IRAM_ATTR void startup_core0_init(){

  user_in_init(user_in_cb);

  onx_u_init();
}


IRAM_ATTR void startup_core0_loop(){ onx_u_loop(); }
IRAM_ATTR void startup_core1_init(){}
IRAM_ATTR void startup_core1_loop(){}





















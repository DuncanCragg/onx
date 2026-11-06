
#include <boards.h>

#include <stdint.h>
#include <stdbool.h>

#include <onn.h>

#include <onx/gpio.h>
#include <onx/log.h>
#include <onx/touch.h>
#include <onx/motion.h>
#include <onx/user-in.h>

#include <user-2d.h>
#include <onx-u.h>

#include <g2d.h>
#include <g3d.h>

#define NO_G3D // DO_G3D

#ifdef DO_G3D
bool face_on = false;
#endif

volatile bool button_pressed=false;

static void button_changed(uint8_t pin, uint8_t type){

  bool is_pressed_event = (gpio_get(BUTTON_1)==BUTTONS_ACTIVE_STATE);
  if(button_pressed == is_pressed_event) return;
  button_pressed = is_pressed_event;

  onn_run_evaluators(buttonuid, 0);
  onn_run_evaluators(useruid, (void*)USER_EVENT_BUTTON);
}

static void charging_changed(uint8_t pin, uint8_t type){
  onn_run_evaluators(batteryuid, 0);
}

static void set_up_gpio(void) {

  gpio_init();

  gpio_mode_cb(CHARGE_SENSE, GPIO_MODE_INPUT, GPIO_RISING_AND_FALLING, charging_changed);
  gpio_mode_cb(BUTTON_1, GPIO_MODE_INPUT_PULLDOWN, GPIO_RISING_AND_FALLING, button_changed);

  gpio_mode(I2C_ENABLE, GPIO_MODE_OUTPUT);
  gpio_set( I2C_ENABLE, 1);

  gpio_mode(LCD_BACKLIGHT, GPIO_MODE_OUTPUT);
  gpio_set( LCD_BACKLIGHT, LEDS_ACTIVE_STATE);
}

static void touched_cb(touch_state_t ts) {

  bool touched = ts.action==TOUCH_ACTION_CONTACT;

  static int16_t screen_touch_x=0; if(touched) screen_touch_x=ts.x;
  static int16_t screen_touch_y=0; if(touched) screen_touch_y=ts.y;

  if(screen_touch_x<0) screen_touch_x=0; if(screen_touch_x>G2D_WIDTH)  screen_touch_x=G2D_WIDTH;
  if(screen_touch_y<0) screen_touch_y=0; if(screen_touch_y>G2D_HEIGHT) screen_touch_y=G2D_HEIGHT;

  static bool pending_untouch=false;

#ifdef DO_G3D
  if(touched && !pending_untouch      &&
     screen_touch_x > G2D_WIDTH  - 30 &&
     screen_touch_y > G2D_HEIGHT - 30   ){

    face_on = !face_on;
  }
#endif

  uint16_t g2d_touch_x;
  uint16_t g2d_touch_y;

  bool ui_touch_event = false;

#ifdef DO_G3D
  if(face_on){
#endif

    g2d_touch_x = screen_touch_x;
    g2d_touch_y = screen_touch_y;

    ui_touch_event = true;

#ifdef DO_G3D
  } else {

    g3d_pick_result pr;
    int obj = g3d_pick(screen_touch_x, screen_touch_y, &pr);

    if(obj == -1){
      if(touched){
         static float pos_d = 0.1f;
         static float yaw_d = 0.01f;
         camera_pos.x += pos_d;
         camera_yaw   += yaw_d;
         if(camera_pos.x > 2.0f || camera_pos.x < -2.0f ){ pos_d = -pos_d; yaw_d = -yaw_d; }
         onn_run_evaluators(useruid, (void*)USER_EVENT_TOUCH);
      }
    }
    else
    if(pr.ui){

      g2d_touch_x = (uint16_t)(pr.u * G2D_WIDTH);
      g2d_touch_y = (uint16_t)(pr.v * G2D_HEIGHT);

      ui_touch_event = true;
    }
  }
#endif

  if(ui_touch_event){
    if(touched){
      user_in_touch_event_1(g2d_touch_x, g2d_touch_y, true);
      g2d_touch_event(true, g2d_touch_x, g2d_touch_y);
    }
    else
    if(pending_untouch){
      user_in_touch_event_1(g2d_touch_x, g2d_touch_y, false);
      g2d_touch_event(false, g2d_touch_x, g2d_touch_y);
    }
  }

  if(touched) pending_untouch = true;
  else
  if(pending_untouch) pending_untouch = false;

  onn_run_evaluators(touchuid, 0);
}

void startup_core0_init(){

  set_up_gpio();

  touch_init(touched_cb);
  motion_init();

  onx_u_init();
}

void startup_core0_loop(){
  onx_u_loop();
}



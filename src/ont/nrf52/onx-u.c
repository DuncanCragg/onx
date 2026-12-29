
#include <boards.h>

#include <stdint.h>
#include <stdbool.h>

#include <onn.h>

#include <onx/gpio.h>
#include <onx/time.h>
#include <onx/log.h>
#include <onx/touch.h>
#include <onx/motion.h>

#include <user/user-2d.h>
#include <onx-u.h>

#include <g2d.h>
#include <g3d.h>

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

void startup_core0_init(){

  set_up_gpio();

  touch_init();

  motion_init();

  onx_u_init();
}

void startup_core0_loop(){ onx_u_loop(); }




#include <boards.h>

#include <stdbool.h>
#include <stdint.h>

#include <onx/boot.h>
#include <onx/mem.h>
#include <onx/log.h>
#include <onx/gpio.h>
#include <onx/seesaw.h>
#include <onx/compass.h>
#include <lib/colours.h>
#include <onx/led-strip.h>
#include <onx/led-matrix.h>
#include <onx/display.h>
#include <onx/touch.h>
#include <onx/motion.h>
#include <onx/user-in.h>

#include "onx-u.h"

#include <io-evaluators.h>

#include <g2d.h>

bool display_on=true;

// ------------------- evaluators ----------------

#define BATT_V_PIN           BATTERY_V
#define BATT_ADC_CHANNEL      0

void magic3_io_evaluators_init(){

  gpio_adc_init(BATT_V_PIN, BATT_ADC_CHANNEL);
}

#define BATT_SMOOTHING       14
#define ADC_TOP_MV         3300
#define ADC_BITS_RANGE     4096
#define BATT_RESISTOR_DIV    7 / 4
#define BATT_ZERO_PERCENT  3400
#define BATT_100_PERCENT   4100
#define BATT_PERCENT_STEPS    2

bool evaluate_battery_in(object* bat, void* d) {

  static int32_t bvprev = 0;
  int32_t bv = gpio_adc_read(BATT_ADC_CHANNEL);
  bv = (bv * (100 - BATT_SMOOTHING) + bvprev * BATT_SMOOTHING) / 100;
  bvprev = bv;

  int16_t mv = bv * ADC_TOP_MV / ADC_BITS_RANGE * BATT_RESISTOR_DIV;
  int16_t pc = ((mv-BATT_ZERO_PERCENT)
                 * 100
                 / ((BATT_100_PERCENT-BATT_ZERO_PERCENT)*BATT_PERCENT_STEPS)
               ) * BATT_PERCENT_STEPS;
  if(pc<0) pc=0;
  if(pc>100) pc=100;

  object_property_set_fmt(bat, "percent", "%d%% %ldmv", pc, mv);

  uint8_t batt=gpio_get(CHARGE_SENSE);
  object_property_set(bat, "status", batt? "powering": "charging");

  return true;
}

bool evaluate_button_in(object* btn, void* d) {
  object_property_set(btn, "state", button_pressed? "down": "up");
  return true;
}

bool evaluate_touch_in(object* tch, void* d) {

  object_property_set_fmt(tch, "coords", "%3d %3d", user_in.touch_x, user_in.touch_y);
  object_property_set(    tch, "state",             user_in.touched? "down": "up");

  return true;
}

// set by the linker (--defsym in the makefile): the address is the value; 0 if unset
extern char BUILD_TIME __attribute__((weak));

bool evaluate_about_in(object* abt, void* d) {

  object_property_set_fmt(abt, "cpu",        "%d%%", boot_cpu());
  object_property_set_fmt(abt, "mem",        "%ld",  mem_used());
  object_property_set_fmt(abt, "build-info", "%lu", (unsigned long)&BUILD_TIME);

  return true;
}

#define DISPLAY_SLEEP_HARD true

bool evaluate_backlight_out(object* blt, void* d) {

  bool light_on=object_property_is(blt, "light", "on");

  if(light_on && !display_on){

    display_wake(DISPLAY_SLEEP_HARD);

    bool mid =object_property_is(blt, "level", "mid");
    bool high=object_property_is(blt, "level", "high");
    gpio_set(LCD_BACKLIGHT, (mid||high)? LEDS_ACTIVE_STATE: !LEDS_ACTIVE_STATE);

    touch_wake();

    display_on=true;

    onn_run_evaluators(useruid, 0);
  }
  else
  if(!light_on && display_on){

    display_on=false;

    touch_sleep();

    gpio_set(LCD_BACKLIGHT, !LEDS_ACTIVE_STATE);

 // need a g2d_blank_screen() here to set to all black;
    g2d_render(false);

    display_sleep(DISPLAY_SLEEP_HARD);
  }
  return true;
}

bool evaluate_motion_in(object* mtn, void* d) {

  motion_state_t ms = motion_sample();

  static int16_t prevx=0;
  static int16_t prevm=0;
  bool viewscreen=(prevx < -300 &&
                   ms.x < -700 &&
                   ms.x > -1200 &&
                   abs(ms.y) < 600 &&
                   abs(prevm) > 70);
  prevx=ms.x;
  prevm=ms.m;

//static uint32_t ticks=0;
//ticks++;
//if(ticks%50 && !viewscreen) return true;

  object_property_set_fmt(mtn, "x-y-z-m", "%d %d %d %d", ms.x, ms.y, ms.z, ms.m);
  object_property_set(mtn, "gesture", viewscreen? "view-screen": "none");

  return true;
}

























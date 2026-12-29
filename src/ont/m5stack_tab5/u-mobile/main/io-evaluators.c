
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
#include <onx/touch.h>
#include <onx/motion.h>
#include <onx/user-in.h>

#include "onx-u.h"

#include <io-evaluators.h>

bool display_on=true;

// ------------------- evaluators ----------------

#define BATT_V_PIN            0
#define BATT_ADC_CHANNEL      0
#define BATT_EVAL_RATE       40 // * 50ms
#define BATT_SMOOTHING       70
#define ADC_TOP_MV         3300
#define ADC_BITS_RANGE     4096
#define BATT_RESISTOR_DIV     2
#define BATT_ZERO_PERCENT  3400
#define BATT_100_PERCENT   4100
#define BATT_PERCENT_STEPS    2

bool evaluate_battery_in(object* bat, void* d) {

  static int32_t num_calls=0;
  num_calls++;
; if(num_calls % BATT_EVAL_RATE) return true;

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























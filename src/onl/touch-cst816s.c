
#include <boards.h>

#include <onx/time.h>
#include <onx/log.h>
#include <onx/gpio.h>
#include <onx/i2c.h>
#include <onx/touch.h>
#include <onx/user-in.h>

#define HYN_REG_POWER_MODE       0xA5
#define HYN_REG_POWER_MODE_SLEEP 0x03

#define TOUCH_ACTION_NONE    0x00 // none
#define TOUCH_ACTION_DOWN    0x01 // up!
#define TOUCH_ACTION_UP      0x02 // up
#define TOUCH_ACTION_CONTACT 0x03 // down

#define TOUCH_X_HIGH 3
#define TOUCH_X_LOW 4
#define TOUCH_Y_HIGH 5
#define TOUCH_Y_LOW 6
#define TOUCH_ACTION 3

static bool initialised = false;

static void* i2c_inst=0;

static void touched_cb(uint8_t pin, uint8_t type) {

  if(!initialised) return;

  uint8_t e;
  uint8_t xyga[9]={0};
  e=i2c_read(i2c_inst, TOUCH_ADDRESS, xyga, sizeof(xyga));
  if(e) return;

  uint16_t x = (xyga[TOUCH_X_HIGH] & 0x0f) << 8 | xyga[TOUCH_X_LOW];
  uint16_t y = (xyga[TOUCH_Y_HIGH] & 0x0f) << 8 | xyga[TOUCH_Y_LOW];
  uint8_t  a = (xyga[TOUCH_ACTION] >> 6)+1;

  bool touched = (a==TOUCH_ACTION_CONTACT);

  // ---------------------------------------
  // this cb is spuriously called by button presses;
  // luckily x+y are set to zero:

  if(!(x+y)) return;

  // ---------------------------------------
  // maybe need to drive touch chip differently; REVISIT:

  if(touched){

    #define TOUCH_OFFSET_X -35
    #define TOUCH_SCALE_X  135/100

    #define TOUCH_OFFSET_Y 0
    #define TOUCH_SCALE_Y  95/100

    #define TOUCH_WIDTH  240
    #define TOUCH_HEIGHT 280

    int16_t xi = TOUCH_OFFSET_X + x * TOUCH_SCALE_X;
    int16_t yi = TOUCH_OFFSET_Y + y * TOUCH_SCALE_Y;

    if(xi<0) xi=0; if(xi>=TOUCH_WIDTH ) xi=TOUCH_WIDTH  - 1;
    if(yi<0) yi=0; if(yi>=TOUCH_HEIGHT) yi=TOUCH_HEIGHT - 1;

    x=(uint16_t)xi;
    y=(uint16_t)yi;

  } else {

    x=0;
    y=0;

  }

  user_in_touch_event_1(x,y, touched);
}

bool touch_init() {

  if(initialised) return true;

  gpio_mode(TOUCH_RESET_PIN, GPIO_MODE_OUTPUT);
  gpio_set( TOUCH_RESET_PIN, 1);

  i2c_inst = i2c_init();

  gpio_mode_cb(TOUCH_IRQ_PIN, GPIO_MODE_INPUT_PULLUP, GPIO_FALLING, touched_cb);

  initialised = true;

  return true;
}

void touch_reset(uint8_t delay) {
  gpio_set( TOUCH_RESET_PIN, 0);
  time_delay_ms(delay);
  gpio_set( TOUCH_RESET_PIN, 1);
}

void touch_sleep() {

  if(!initialised) return;

  touch_reset(5);
  time_delay_ms(50);

  i2c_write_reg_byte(i2c_inst, TOUCH_ADDRESS, HYN_REG_POWER_MODE, HYN_REG_POWER_MODE_SLEEP);
}

void touch_wake() {

  if(!initialised) return;

  touch_reset(5);
  time_delay_ms(50);
}



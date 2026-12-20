
#include <boards.h>
#include <stdint.h>
#include <nrf.h>
#include <nrf_gpio.h>
#include <nrfx_saadc.h>
#include <sync-and-mem.h>
#include <onx/log.h>
#include <onx/gpio.h>

static volatile bool initialised=false;

void gpio_init() {
  if(initialised) return;
  NRF_GPIOTE->EVENTS_PORT = 0; volatile uint32_t readit=NRF_GPIOTE->EVENTS_PORT; (void)readit;
  NRF_GPIOTE->INTENSET = GPIOTE_INTENSET_PORT_Msk;
  NVIC_SetPriority(GPIOTE_IRQn, 2);
  NVIC_EnableIRQ(GPIOTE_IRQn);
  initialised=true;
}

void gpio_mode(uint8_t pin, uint8_t mode)
{
    switch (mode){
    case GPIO_MODE_INPUT:
      nrf_gpio_cfg(pin,
                   GPIO_PIN_CNF_DIR_Input,
                   GPIO_PIN_CNF_INPUT_Connect,
                   GPIO_PIN_CNF_PULL_Disabled,
                   GPIO_PIN_CNF_DRIVE_S0S1,
                   GPIO_PIN_CNF_SENSE_Disabled
      );
    break;
    case GPIO_MODE_INPUT_PULLUP:
      nrf_gpio_cfg(pin,
                   GPIO_PIN_CNF_DIR_Input,
                   GPIO_PIN_CNF_INPUT_Connect,
                   GPIO_PIN_CNF_PULL_Pullup,
                   GPIO_PIN_CNF_DRIVE_S0S1,
                   GPIO_PIN_CNF_SENSE_Disabled
      );
    break;
    case GPIO_MODE_INPUT_PULLDOWN:
      nrf_gpio_cfg(pin,
                   GPIO_PIN_CNF_DIR_Input,
                   GPIO_PIN_CNF_INPUT_Connect,
                   GPIO_PIN_CNF_PULL_Pulldown,
                   GPIO_PIN_CNF_DRIVE_S0S1,
                   GPIO_PIN_CNF_SENSE_Disabled
      );
    break;
    case GPIO_MODE_OUTPUT:
      // use baremetal:
      // NRF_GPIO->PIN_CNF[pin] =
      //     (GPIO_PIN_CNF_DIR_Output << GPIO_PIN_CNF_DIR_Pos) |
      //     (GPIO_PIN_CNF_DRIVE_H0H1 << GPIO_PIN_CNF_DRIVE_Pos) |
      //     (GPIO_PIN_CNF_INPUT_Disconnect << GPIO_PIN_CNF_INPUT_Pos) |
      //     (GPIO_PIN_CNF_PULL_Disabled << GPIO_PIN_CNF_PULL_Pos) |
      //     (GPIO_PIN_CNF_SENSE_Disabled << GPIO_PIN_CNF_SENSE_Pos);
      nrf_gpio_cfg(pin,
                   GPIO_PIN_CNF_DIR_Output,
                   GPIO_PIN_CNF_INPUT_Connect, // REVISIT: ??
                   GPIO_PIN_CNF_PULL_Disabled,
                   GPIO_PIN_CNF_DRIVE_H0H1,
                   GPIO_PIN_CNF_SENSE_Disabled
      );
    break;
    }
}

typedef struct gpio_interrupt {
  uint8_t     pin;
  uint8_t     mode;
  uint8_t     edge;
  gpio_pin_cb cb;
  uint8_t     last_state;
} gpio_interrupt;

#define MAX_GPIO_INTERRUPTS 8
static uint8_t                 top_gpio_interrupt=0;
static volatile gpio_interrupt gpio_interrupts[MAX_GPIO_INTERRUPTS];

/* ISR-produced, main-loop-consumed callback queue. */
#define GPIO_CALLBACK_QUEUE_SIZE 32u

typedef struct {
  gpio_pin_cb cb;
  uint8_t pin;
  uint8_t edge;
} gpio_callback_event_t;

static gpio_callback_event_t callback_queue[GPIO_CALLBACK_QUEUE_SIZE];
static volatile uint8_t callback_head=0;
static volatile uint8_t callback_tail=0;
static volatile uint32_t callback_overflows=0;
static uint32_t callback_overflows_reported=0;

static void gpio_queue_callback(gpio_pin_cb cb, uint8_t pin, uint8_t edge) {
  if(!cb) return;

  uint8_t next=(uint8_t)((callback_head+1u) % GPIO_CALLBACK_QUEUE_SIZE);
  if(next==callback_tail){
    if(callback_overflows!=UINT32_MAX) callback_overflows++;
    return;
  }

  callback_queue[callback_head].cb=cb;
  callback_queue[callback_head].pin=pin;
  callback_queue[callback_head].edge=edge;
  __DMB();
  callback_head=next;
}

void set_sense(int pin, int hi_lo_dis)
{
  if(pin<32){
    NRF_P0->PIN_CNF[pin] &= ~GPIO_PIN_CNF_SENSE_Msk;
    NRF_P0->PIN_CNF[pin] |= (hi_lo_dis << GPIO_PIN_CNF_SENSE_Pos);
  }
#if (GPIO_COUNT == 2)
  else{
    NRF_P1->PIN_CNF[pin-32] &= ~GPIO_PIN_CNF_SENSE_Msk;
    NRF_P1->PIN_CNF[pin-32] |= (hi_lo_dis << GPIO_PIN_CNF_SENSE_Pos);
  }
#endif
}

bool get_latch_and_clear(uint8_t pin)
{
  bool r=false;
  if(pin<32){
    uint32_t b=1<<pin;
    r=!!(NRF_P0->LATCH & b);
    if(r) NRF_P0->LATCH=b;
  }
#if (GPIO_COUNT == 2)
  else{
    uint32_t b=1<<(pin-32);
    r=!!(NRF_P1->LATCH & b);
    if(r) NRF_P0->LATCH=b;
  }
#endif
  return r;
}

void GPIOTE_IRQHandler()
{
  if(!(NRF_GPIOTE->EVENTS_PORT)) return;

  gpio_disable_interrupts();

  NRF_GPIOTE->EVENTS_PORT = 0; volatile uint32_t readit=NRF_GPIOTE->EVENTS_PORT; (void)readit;

  for(uint8_t i=0; i<top_gpio_interrupt; i++){

    uint8_t pin=gpio_interrupts[i].pin;

    bool latched=get_latch_and_clear(pin);

    uint8_t state=gpio_get(pin);

    set_sense(pin, state? GPIO_PIN_CNF_SENSE_Low: GPIO_PIN_CNF_SENSE_High);

    bool changed=(state!=gpio_interrupts[i].last_state);

    if(!(changed || latched)) continue;

    gpio_interrupts[i].last_state=state;

    bool quick_change=(!changed && latched);
#define NO_LOG_GPIO_SUCESSS
#ifdef  DO_LOG_GPIO_SUCESSS
    if(changed && !latched) log_write("pin %d not DETECTed but change read\n", pin);
    if(quick_change)        log_write("pin %d quick change missed but DETECTed by LATCH\n", pin);
#endif

    switch(gpio_interrupts[i].edge){
      case(GPIO_RISING):             { if(quick_change ||  state) gpio_queue_callback(gpio_interrupts[i].cb, pin, GPIO_RISING);                      break; }
      case(GPIO_FALLING):            { if(quick_change || !state) gpio_queue_callback((gpio_pin_cb)gpio_interrupts[i].cb, pin, GPIO_FALLING);                     break; }
      case(GPIO_RISING_AND_FALLING): {                            gpio_queue_callback((gpio_pin_cb)gpio_interrupts[i].cb, pin, state? GPIO_RISING: GPIO_FALLING); break; }
    }
  }
}

void gpio_mode_cb(uint8_t pin, uint8_t mode, uint8_t edge, gpio_pin_cb cb)
{
  gpio_mode(pin, mode);
  if(top_gpio_interrupt==MAX_GPIO_INTERRUPTS) return;
  uint8_t i=top_gpio_interrupt++;
  gpio_interrupts[i].pin=pin;
  gpio_interrupts[i].mode=mode;
  gpio_interrupts[i].edge=edge;
  gpio_interrupts[i].cb=cb;
  uint8_t state=gpio_get(pin);
  gpio_interrupts[i].last_state=state;
  set_sense(pin, state? GPIO_PIN_CNF_SENSE_Low: GPIO_PIN_CNF_SENSE_High);
}

void gpio_enable_interrupts()
{
  for(uint8_t i=0; i<top_gpio_interrupt; i++){
    uint8_t pin=gpio_interrupts[i].pin;
    uint8_t state=gpio_get(pin);
    gpio_interrupts[i].last_state=state;
    set_sense(pin, state? GPIO_PIN_CNF_SENSE_Low: GPIO_PIN_CNF_SENSE_High);
  }
}

void gpio_disable_interrupts()
{
  for(uint8_t i=0; i<top_gpio_interrupt; i++){
    set_sense(gpio_interrupts[i].pin, GPIO_PIN_CNF_SENSE_Disabled);
  }
}

uint8_t gpio_get(uint8_t pin)
{
  return nrf_gpio_pin_read(pin);
}

void gpio_set(uint8_t pin, uint8_t value)
{
  if (value) nrf_gpio_pin_set(pin);
  else       nrf_gpio_pin_clear(pin);
}

void gpio_toggle(uint8_t pin)
{
  nrf_gpio_pin_toggle(pin);
}

void saadc_event(nrfx_saadc_evt_t const * event) { }

void gpio_adc_init(uint8_t pin, uint8_t channel) {

  nrfx_saadc_config_t adc_config = NRFX_SAADC_DEFAULT_CONFIG;
  nrfx_saadc_init(&adc_config, saadc_event);

  nrf_saadc_channel_config_t adc_channel_config = {
          .resistor_p = NRF_SAADC_RESISTOR_DISABLED,
          .resistor_n = NRF_SAADC_RESISTOR_DISABLED,
          .gain       = NRF_SAADC_GAIN1_6,            //  \__ ADC Vin = 0..0.6V*6= 0..3.6V
          .reference  = NRF_SAADC_REFERENCE_INTERNAL, //  /   0.6V
  //      .gain       = NRF_SAADC_GAIN1_4,            //  \__ ADC Vin = 0..VDD/4*4 = 0..VDD
  //      .reference  = NRF_SAADC_REFERENCE_VDD4,     //  /
          .acq_time   = NRF_SAADC_ACQTIME_3US,
          .mode       = NRF_SAADC_MODE_SINGLE_ENDED,
          .burst      = NRF_SAADC_BURST_DISABLED,
          .pin_p      = pin,
          .pin_n      = NRF_SAADC_INPUT_DISABLED
  };
  nrfx_saadc_channel_init(channel, &adc_channel_config);

  NRF_SAADC->RESOLUTION = SAADC_RESOLUTION_VAL_10bit;

  // See https://github.com/adafruit/Adafruit_nRF52_Arduino/blob/master/cores/nRF5/wiring_analog_nRF52.c
  // for bare metal code and above Vref stuff
}

int16_t gpio_adc_read(uint8_t channel) {
  gpio_wake();
  nrf_saadc_value_t value = 0;
  nrfx_saadc_sample_convert(channel, &value);
  return value;
}

void gpio_show_power_status(){

  bool vddh = (NRF_POWER->MAINREGSTATUS &
                             (POWER_MAINREGSTATUS_MAINREGSTATUS_High << POWER_MAINREGSTATUS_MAINREGSTATUS_Pos));
  bool usb  = (NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_VBUSDETECT_Msk);

  log_write("DCDCEN: %lu, DCDCEN0: %lu\n", NRF_POWER->DCDCEN, NRF_POWER->DCDCEN0);
  log_write("MAINREGSTATUS: %s (%x)\n", vddh? "VDDH" : "VDD", NRF_POWER->MAINREGSTATUS);
  log_write("USB power: %s\n", usb? "yes" : "no");
}

bool gpio_usb_powered(){
  return NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_VBUSDETECT_Msk;
}

static bool sleeping=false;
void gpio_sleep()
{
  if(sleeping) return;
  sleeping=true;
  NRF_SAADC->ENABLE=(SAADC_ENABLE_ENABLE_Disabled << SAADC_ENABLE_ENABLE_Pos);
}

void gpio_wake()
{
  if(!sleeping) return;
  sleeping=false;
  NRF_SAADC->ENABLE=(SAADC_ENABLE_ENABLE_Enabled << SAADC_ENABLE_ENABLE_Pos);
}



/* Run after the hardware ISR has recorded events. Application callbacks may
   perform I/O, allocate memory, or enter ONN; none of that belongs in an ISR. */
void gpio_loop(void) {
  if(in_interrupt_context()) { log_write("gpio_loop called in interrupt context\\n"); return; }

  uint8_t stop=callback_head;
  while(callback_tail!=stop){
    uint8_t tail=callback_tail;
    gpio_callback_event_t event=callback_queue[tail];
    __DMB();
    callback_tail=(uint8_t)((tail+1u) % GPIO_CALLBACK_QUEUE_SIZE);
    if(event.cb) event.cb(event.pin, event.edge);
  }

  uint32_t overflows=callback_overflows;
  if(overflows!=callback_overflows_reported){
    uint32_t dropped=overflows-callback_overflows_reported;
    callback_overflows_reported=overflows;
    log_write("gpio: dropped %lu deferred callback(s) (total %lu)\n",
              (unsigned long)dropped, (unsigned long)overflows);
  }
}

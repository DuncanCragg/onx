
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <esp_timer.h>
#include <esp_attr.h>
#include <esp_rom_sys.h>
#include <esp_log.h>
#include <esp_sleep.h>

#include <sdkconfig.h>

#include <sync-and-mem.h>

#include <onx/time.h>
#include <onx/log.h>
#include <onx/irq-callbacks.h>

// ----------------------------------------------------

static volatile bool initialised=false;

static CRITICAL_SECTION epoch_cs = { .lock = ATOMIC_FLAG_INIT };
static uint64_t epoch_base_seconds=1675959628;
static int64_t epoch_base_us=0;

void time_init_set(uint64_t es) {
  if(es) time_es_set(es);
  time_init();
}

void time_init() {
  if(initialised) return;
  initialised=true;
}

// ----------------------------------------------------

uint64_t time_es() {
  if(!initialised) return 0;
  int64_t now=esp_timer_get_time();
  CRITICAL_SECTION_ENTER(epoch_cs);
  uint64_t es=epoch_base_seconds+
              (uint64_t)(now-epoch_base_us)/1000000ULL;
  CRITICAL_SECTION_EXIT(epoch_cs);
  return es;
}

void time_es_set(uint64_t es) {
  int64_t now=initialised? esp_timer_get_time(): 0;
  CRITICAL_SECTION_ENTER(epoch_cs);
  epoch_base_seconds=es;
  epoch_base_us=now;
  CRITICAL_SECTION_EXIT(epoch_cs);
}

uint32_t time_s() {
  if(!initialised) return 0;
  uint64_t t64 = esp_timer_get_time();
  return (uint32_t)(t64/(1000*1000));
}

uint64_t time_ms(){
  if(!initialised) return 0;
  uint64_t t64 = esp_timer_get_time();
  return t64/1000;
}

// REVISIT: this and many others shouldn't be in flash:
uint64_t time_us(){
  if(!initialised) return 0;
  uint64_t t64 = esp_timer_get_time();
  return t64;
}

// ----------------------------------------------------

void time_delay_ms(uint32_t ms) {
  if(!ms) return;
  if(in_interrupt_context()){
    log_write("time_delay_ms called in interrupt context\n");
;   return;
  }
  esp_rom_delay_us(ms * 1000);
}

void time_delay_us(uint32_t us) {
  if(!us) return;
  if(in_interrupt_context()){
    if(us<=10) esp_rom_delay_us(us);
    else log_write("long time_delay_us called in interrupt context\n");
;   return;
  }
  esp_rom_delay_us(us);
}

// ----------------------------------------------------

uint16_t time_tick(time_up_cb cb, void* arg, uint32_t every_ms){

  if(!initialised) return 0;
  if(in_interrupt_context()) { log_write("time_tick called in interrupt context\n"); return 0; }

  if(!cb || !every_ms) return 0;

  const esp_timer_create_args_t periodic_timer_args = {
    .callback = cb,
    .arg = arg,
    .dispatch_method = ESP_TIMER_ISR,
    .skip_unhandled_events = true,
    .name = "periodic"
  };
  esp_timer_handle_t periodic_timer;
  esp_timer_create(&periodic_timer_args, &periodic_timer);
  esp_timer_start_periodic(periodic_timer, every_ms*1000);
  return 0;
}

uint16_t time_once(time_up_cb cb, void* arg, uint32_t after_ms){

  if(!initialised) return 0;
  if(in_interrupt_context()) { log_write("time_once called in interrupt context\n"); return 0; }

  if(!cb || !after_ms) return 0;

  const esp_timer_create_args_t oneshot_timer_args = {
    .callback = cb,
    .arg = arg,
    .dispatch_method = ESP_TIMER_ISR,
    .skip_unhandled_events = true,
    .name = "one-shot"
  };
  esp_timer_handle_t oneshot_timer;
  esp_timer_create(&oneshot_timer_args, &oneshot_timer);
  esp_timer_start_once(oneshot_timer, after_ms*1000);
  return 0;
}

bool time_stop(uint16_t id) {
  return false;
}

// ----------------------------------------------------





/* ESP_TIMER_ISR dispatches timer callbacks directly in interrupt context.
   This platform currently has no deferred hardware callbacks. */
void irq_callbacks_loop(void) {}

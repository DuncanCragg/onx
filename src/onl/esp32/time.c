#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <esp_timer.h>
#include <esp_attr.h>
#include <esp_rom_sys.h>
#include <esp_log.h>
#include <esp_sleep.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sdkconfig.h>

#include <sync-and-mem.h>

#include <onx/time.h>
#include <onx/log.h>
#include <onx/irq-callbacks.h>

// ----------------------------------------------------

#define TIME_MAX_TIMERS 16u
#define TIME_ID_SLOT_BITS 4u
#define TIME_ID_SLOT_MASK ((1u << TIME_ID_SLOT_BITS) - 1u)
#define TIME_ID_GENERATION_MAX (UINT16_MAX >> TIME_ID_SLOT_BITS)

typedef struct {
  bool active;
  bool periodic;
  bool callback_running;
  bool delete_by_stopper;
  uint16_t generation;
  esp_timer_handle_t timer;
  time_up_cb cb;
  void* arg;
} time_slot_t;

static time_slot_t slots[TIME_MAX_TIMERS];
static CRITICAL_SECTION timer_cs = { .lock = ATOMIC_FLAG_INIT };
static TaskHandle_t time_timer_task=0;

/* Keep the lock discipline explicit: the lock is also used by timer callbacks. */
static uint32_t time_timer_lock(void) {
  return critical_section_enter_blocking(&timer_cs);
}

static void time_timer_unlock(uint32_t state) {
  critical_section_exit(&timer_cs,state);
}

static int time_alloc_slot(void) {
  for(unsigned i=0;i<TIME_MAX_TIMERS;i++)
    if(!slots[i].active && !slots[i].callback_running && !slots[i].timer)
      return (int)i;
  return -1;
}

static uint16_t time_next_generation(uint16_t generation) {
  uint16_t next=(uint16_t)((generation+1u)&TIME_ID_GENERATION_MAX);
  return next? next: 1;
}

/* ESP timer task dispatch keeps callbacks out of interrupt context. Expired
   one-shot timer objects are deleted after their callback, not leaked until
   device shutdown. */
static void time_timer_dispatch(void* arg) {
  time_slot_t* slot=(time_slot_t*)arg;
  time_up_cb cb=0;
  void* user_arg=0;
  esp_timer_handle_t timer=0;

  uint32_t state=time_timer_lock();
  time_timer_task=xTaskGetCurrentTaskHandle();
  timer=slot->timer;
  if(timer){
    slot->callback_running=true;
    if(slot->active){
      cb=slot->cb;
      user_arg=slot->arg;
      if(!slot->periodic) slot->active=false;
    }
  }
  time_timer_unlock(state);

  if(cb) cb(user_arg);

  bool delete_timer=false;
  state=time_timer_lock();
  if(timer && slot->timer==timer){
    if(!slot->active && !slot->delete_by_stopper){
      slot->timer=0;
      slot->cb=0;
      slot->arg=0;
      delete_timer=true;
    }
    slot->callback_running=false;
  }
  time_timer_unlock(state);

  /* ESP-IDF permits deleting an expired one-shot from its own callback. */
  if(delete_timer) esp_timer_delete(timer);
}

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
  CRITICAL_SECTION_ENTER(epoch_cs);
  int64_t now=esp_timer_get_time();
  uint64_t es=epoch_base_seconds+
              (uint64_t)(now-epoch_base_us)/1000000ULL;
  CRITICAL_SECTION_EXIT(epoch_cs);
  return es;
}

void time_es_set(uint64_t es) {
  CRITICAL_SECTION_ENTER(epoch_cs);
  epoch_base_seconds=es;
  epoch_base_us=initialised? esp_timer_get_time(): 0;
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

static uint16_t time_once_or_tick(time_up_cb cb, void* arg,
                                  uint32_t timeout_ms, bool periodic) {
  if(!initialised || in_interrupt_context() || !cb || !timeout_ms) return 0;

  uint64_t timeout_us=(uint64_t)timeout_ms*1000ULL;
  if(timeout_us>INT64_MAX) return 0;

  uint32_t state=time_timer_lock();
  int index=time_alloc_slot();
  if(index<0){
    time_timer_unlock(state);
    return 0;
  }

  time_slot_t* slot=&slots[index];
  uint16_t generation=time_next_generation(slot->generation);
  slot->generation=generation;
  slot->active=true;
  slot->periodic=periodic;
  slot->callback_running=false;
  slot->delete_by_stopper=false;
  slot->timer=0;
  slot->cb=cb;
  slot->arg=arg;
  time_timer_unlock(state);

  esp_timer_create_args_t timer_args={
    .callback=time_timer_dispatch,
    .arg=slot,
    .dispatch_method=ESP_TIMER_TASK,
    .skip_unhandled_events=periodic,
    .name=periodic? "periodic":"one-shot"
  };

  esp_timer_handle_t timer=0;
  if(esp_timer_create(&timer_args,&timer)!=ESP_OK){
    state=time_timer_lock();
    if(slot->generation==generation){
      slot->active=false;
      slot->cb=0;
      slot->arg=0;
    }
    time_timer_unlock(state);
    return 0;
  }

  state=time_timer_lock();
  if(slot->generation!=generation || !slot->active){
    time_timer_unlock(state);
    esp_timer_delete(timer);
    return 0;
  }
  slot->timer=timer;
  time_timer_unlock(state);

  esp_err_t err=periodic?
    esp_timer_start_periodic(timer,timeout_us):
    esp_timer_start_once(timer,timeout_us);
  if(err!=ESP_OK){
    state=time_timer_lock();
    if(slot->timer==timer){
      slot->active=false;
      slot->timer=0;
      slot->cb=0;
      slot->arg=0;
    }
    time_timer_unlock(state);
    esp_timer_delete(timer);
    return 0;
  }

  return (uint16_t)((generation<<TIME_ID_SLOT_BITS)|(uint16_t)index);
}

uint16_t time_tick(time_up_cb cb, void* arg, uint32_t every_ms) {
  return time_once_or_tick(cb,arg,every_ms,true);
}

uint16_t time_once(time_up_cb cb, void* arg, uint32_t after_ms) {
  return time_once_or_tick(cb,arg,after_ms,false);
}

bool time_stop(uint16_t id) {
  uint16_t index=(uint16_t)(id & TIME_ID_SLOT_MASK);
  uint16_t generation=(uint16_t)(id >> TIME_ID_SLOT_BITS);
  if(!generation || index>=TIME_MAX_TIMERS) return false;

  uint32_t state=time_timer_lock();
  /* Blocking from the ESP timer task would deadlock that dispatcher. A timer
     callback may stop timers from ordinary application context, not from
     within another timer callback. */
  if(time_timer_task && xTaskGetCurrentTaskHandle()==time_timer_task){
    time_timer_unlock(state);
    return false;
  }

  time_slot_t* slot=&slots[index];
  if(slot->generation!=generation || !slot->active || !slot->timer){
    time_timer_unlock(state);
    return false;
  }

  slot->active=false;
  slot->generation=time_next_generation(slot->generation);
  slot->delete_by_stopper=true;
  esp_timer_handle_t timer=slot->timer;
  time_timer_unlock(state);

  /* Wait for an already-dispatched callback to leave the timer task before
     deleting the handle or allowing the slot to be reused. */
  esp_err_t err=esp_timer_stop_blocking(timer,portMAX_DELAY);
  if(err!=ESP_OK){
    state=time_timer_lock();
    if(slot->timer==timer) slot->delete_by_stopper=false;
    time_timer_unlock(state);
    return false;
  }

  bool delete_timer=false;
  state=time_timer_lock();
  if(slot->timer==timer && !slot->callback_running){
    slot->timer=0;
    slot->cb=0;
    slot->arg=0;
    slot->delete_by_stopper=false;
    delete_timer=true;
  }
  time_timer_unlock(state);

  if(delete_timer) esp_timer_delete(timer);
  return delete_timer;
}

// ----------------------------------------------------

/* ESP32 timers are dispatched from the esp_timer task, so callbacks may use
   normal application APIs. */
void irq_callbacks_loop(void) {}

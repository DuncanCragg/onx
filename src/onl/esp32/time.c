#include <stdint.h>
#include <stdbool.h>

#include <sdkconfig.h>
#include <esp_timer.h>
#include <esp_attr.h>
#include <esp_rom_sys.h>

#include <sync-and-mem.h>

#include <onx/time.h>
#include <onx/log.h>
#include <onx/irq-callbacks.h>

#if !defined(CONFIG_ESP_TIMER_SUPPORTS_ISR_DISPATCH_METHOD) || \
    !CONFIG_ESP_TIMER_SUPPORTS_ISR_DISPATCH_METHOD
#error "ONX ESP32 timers require ESP_TIMER_ISR dispatch"
#endif

// ----------------------------------------------------

#define TIME_MAX_TIMERS 16u
#define TIME_ID_SLOT_BITS 4u
#define TIME_ID_SLOT_MASK ((1u << TIME_ID_SLOT_BITS) - 1u)
#define TIME_ID_GENERATION_MAX (UINT16_MAX >> TIME_ID_SLOT_BITS)

typedef struct {
  bool active;
  bool periodic;
  bool callback_running;
  bool stopping;
  uint16_t generation;
  esp_timer_handle_t timer;
  time_up_cb cb;
  void* arg;
} time_slot_t;

/* Timer objects are created lazily and retained for reuse. This bounds ESP
   timer allocations and avoids deleting or allocating anything in an ISR. */
static time_slot_t slots[TIME_MAX_TIMERS];
static CRITICAL_SECTION timer_cs = { .lock = ATOMIC_FLAG_INIT };

static inline uint32_t IRAM_ATTR time_timer_lock(void) {
  return critical_section_enter_blocking(&timer_cs);
}

static inline void IRAM_ATTR time_timer_unlock(uint32_t state) {
  critical_section_exit(&timer_cs,state);
}

static uint16_t time_next_generation(uint16_t generation) {
  uint16_t next=(uint16_t)((generation+1u)&TIME_ID_GENERATION_MAX);
  return next? next: 1;
}

/* Reserve an idle slot. esp_timer_is_active() is checked outside our lock:
   it also reports a callback which has entered the ESP timer dispatcher but
   has not yet returned, so the handle cannot be restarted too early. */
static int time_alloc_slot(uint16_t* generation) {
  for(unsigned i=0;i<TIME_MAX_TIMERS;i++) {
    time_slot_t* slot=&slots[i];
    uint32_t state=time_timer_lock();
    bool available=!slot->active && !slot->callback_running && !slot->stopping;
    esp_timer_handle_t timer=slot->timer;
    uint16_t old_generation=slot->generation;
    time_timer_unlock(state);

    if(!available || (timer && esp_timer_is_active(timer))) continue;

    state=time_timer_lock();
    if(slot->active || slot->callback_running || slot->stopping ||
       slot->timer!=timer || slot->generation!=old_generation) {
      time_timer_unlock(state);
      continue;
    }

    slot->active=true; // reserve before creating or starting the timer
    slot->generation=time_next_generation(slot->generation);
    *generation=slot->generation;
    time_timer_unlock(state);
    return (int)i;
  }
  return -1;
}

/* ESP_TIMER_ISR calls this directly from interrupt context. Keep it short:
   copy the callback under the cross-core lock, invoke it without the lock,
   then mark the slot idle when a one-shot or cancelled timer has drained. */
static void IRAM_ATTR time_timer_dispatch(void* arg) {
  time_slot_t* slot=(time_slot_t*)arg;
  if(!slot) return;

  time_up_cb cb=0;
  void* user_arg=0;

  uint32_t state=time_timer_lock();
  slot->callback_running=true;
  if(slot->active) {
    cb=slot->cb;
    user_arg=slot->arg;
    if(!slot->periodic) slot->active=false;
  }
  time_timer_unlock(state);

  if(cb) cb(user_arg);

  state=time_timer_lock();
  slot->callback_running=false;
  if(!slot->active) {
    slot->cb=0;
    slot->arg=0;
  }
  time_timer_unlock(state);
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
  CRITICAL_SECTION_ENTER(epoch_cs);
  if(!initialised) {
    epoch_base_us=esp_timer_get_time();
    initialised=true;
  }
  CRITICAL_SECTION_EXIT(epoch_cs);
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
  uint64_t t64=esp_timer_get_time();
  return (uint32_t)(t64/(1000*1000));
}

uint64_t time_ms() {
  if(!initialised) return 0;
  return esp_timer_get_time()/1000;
}

uint64_t time_us() {
  if(!initialised) return 0;
  return esp_timer_get_time();
}

// ----------------------------------------------------

void time_delay_ms(uint32_t ms) {
  if(!ms) return;
  if(in_interrupt_context()) return;
  esp_rom_delay_us(ms * 1000);
}

void time_delay_us(uint32_t us) {
  if(!us) return;
  if(in_interrupt_context()){
    if(us<=10) esp_rom_delay_us(us);
    return;
  }
  esp_rom_delay_us(us);
}

// ----------------------------------------------------

static uint16_t time_once_or_tick(time_up_cb cb, void* arg,
                                  uint32_t timeout_ms, bool periodic) {
  if(!initialised || in_interrupt_context() || !cb || !timeout_ms) return 0;

  uint64_t timeout_us=(uint64_t)timeout_ms*1000ULL;
  uint16_t generation=0;
  int index=time_alloc_slot(&generation);
  if(index<0) return 0;

  time_slot_t* slot=&slots[index];
  uint32_t state=time_timer_lock();
  slot->periodic=periodic;
  slot->cb=cb;
  slot->arg=arg;
  esp_timer_handle_t timer=slot->timer;
  time_timer_unlock(state);

  if(!timer) {
    const esp_timer_create_args_t timer_args={
      .callback=time_timer_dispatch,
      .arg=slot,
      .dispatch_method=ESP_TIMER_ISR,
      .skip_unhandled_events=true,
      .name="onx"
    };

    if(esp_timer_create(&timer_args,&timer)!=ESP_OK) {
      state=time_timer_lock();
      if(slot->generation==generation) {
        slot->active=false;
        slot->cb=0;
        slot->arg=0;
      }
      time_timer_unlock(state);
      return 0;
    }

    state=time_timer_lock();
    slot->timer=timer;
    time_timer_unlock(state);
  }

  esp_err_t err=periodic?
    esp_timer_start_periodic(timer,timeout_us):
    esp_timer_start_once(timer,timeout_us);

  if(err!=ESP_OK) {
    state=time_timer_lock();
    if(slot->generation==generation) {
      slot->active=false;
      slot->cb=0;
      slot->arg=0;
    }
    time_timer_unlock(state);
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
  if(!id || in_interrupt_context()) return false;

  uint16_t index=(uint16_t)(id & TIME_ID_SLOT_MASK);
  uint16_t generation=(uint16_t)(id >> TIME_ID_SLOT_BITS);
  if(!generation || index>=TIME_MAX_TIMERS) return false;

  uint32_t state=time_timer_lock();
  time_slot_t* slot=&slots[index];
  if(slot->generation!=generation || !slot->timer ||
     (!slot->active && !slot->callback_running)) {
    time_timer_unlock(state);
    return false;
  }

  /* Invalidate the handle before stopping the hardware timer. A callback
     which races with this point will see active=false and will not call the
     user callback. Keep the slot reserved until the ISR has drained. */
  slot->active=false;
  slot->stopping=true;
  slot->generation=time_next_generation(slot->generation);
  esp_timer_handle_t timer=slot->timer;
  time_timer_unlock(state);

  esp_err_t err=esp_timer_stop(timer);
  if(err!=ESP_OK && err!=ESP_ERR_INVALID_STATE) return false;

  /* esp_timer_stop() disarms future callbacks but does not wait for one which
     has already started. is_active() stays true until that callback returns. */
  while(esp_timer_is_active(timer)) esp_rom_delay_us(1);

  state=time_timer_lock();
  if(slot->timer==timer && slot->stopping) {
    slot->cb=0;
    slot->arg=0;
    slot->callback_running=false;
    slot->stopping=false;
  }
  time_timer_unlock(state);
  return true;
}

// ----------------------------------------------------

/* ESP32 timer callbacks are dispatched directly from the ESP Timer ISR. */
void irq_callbacks_loop(void) {}

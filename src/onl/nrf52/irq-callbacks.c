#include <stdint.h>
#include <limits.h>

#include "sync-and-mem.h"
#include "irq-callbacks.h"

#include <onx/log.h>
#include <onx/irq-callbacks.h>

#define IRQ_CALLBACK_QUEUE_SIZE 64u
#define IRQ_CALLBACK_QUEUE_MASK (IRQ_CALLBACK_QUEUE_SIZE - 1u)

typedef enum {
  IRQ_CALLBACK_TIMER,
  IRQ_CALLBACK_GPIO
} irq_callback_type_t;

typedef struct {
  irq_callback_type_t type;
  union {
    struct {
      time_up_cb cb;
      void* arg;
      volatile uint16_t* generation;
      uint16_t expected_generation;
      volatile uint8_t* queued_count;
    } timer;
    struct {
      gpio_pin_cb cb;
      uint8_t pin;
      uint8_t edge;
    } gpio;
  } callback;
} irq_callback_event_t;

static irq_callback_event_t callback_queue[IRQ_CALLBACK_QUEUE_SIZE];
static volatile uint8_t callback_head=0;
static volatile uint8_t callback_tail=0;
static volatile uint32_t callback_overflows=0;
static uint32_t callback_overflows_reported=0;

/* Timer and GPIOTE interrupts are separate producers. Serialise this short
   insertion so a higher-priority interrupt cannot overwrite the same slot. */
static bool enqueue_callback(const irq_callback_event_t* event) {
  bool queued=false;
  uint8_t irq_state=0;
  app_util_critical_region_enter(&irq_state);

  uint8_t head=callback_head;
  uint8_t next=(uint8_t)((head+1u) & IRQ_CALLBACK_QUEUE_MASK);
  if(next==callback_tail){
    if(callback_overflows != UINT32_MAX) callback_overflows++;
  }
  else{
    callback_queue[head].type=event->type;
    if(event->type==IRQ_CALLBACK_TIMER){
      callback_queue[head].callback.timer.cb=event->callback.timer.cb;
      callback_queue[head].callback.timer.arg=event->callback.timer.arg;
      callback_queue[head].callback.timer.generation=event->callback.timer.generation;
      callback_queue[head].callback.timer.expected_generation=
        event->callback.timer.expected_generation;
      callback_queue[head].callback.timer.queued_count=event->callback.timer.queued_count;
      if(event->callback.timer.queued_count &&
         *event->callback.timer.queued_count < UINT8_MAX){
        (*event->callback.timer.queued_count)++;
      }
    }
    else{
      callback_queue[head].callback.gpio.cb=event->callback.gpio.cb;
      callback_queue[head].callback.gpio.pin=event->callback.gpio.pin;
      callback_queue[head].callback.gpio.edge=event->callback.gpio.edge;
    }
    __DMB();
    callback_head=next;
    queued=true;
  }

  app_util_critical_region_exit(irq_state);
  return queued;
}

bool irq_callbacks_enqueue_timer(time_up_cb cb, void* arg,
                                 volatile uint16_t* generation,
                                 uint16_t expected_generation,
                                 volatile uint8_t* queued_count) {
  if(!cb || !generation || !queued_count) return false;

  irq_callback_event_t event={
    .type=IRQ_CALLBACK_TIMER,
    .callback.timer={
      .cb=cb,
      .arg=arg,
      .generation=generation,
      .expected_generation=expected_generation,
      .queued_count=queued_count
    }
  };
  return enqueue_callback(&event);
}

void irq_callbacks_enqueue_gpio(gpio_pin_cb cb, uint8_t pin, uint8_t edge) {
  if(!cb) return;

  irq_callback_event_t event={
    .type=IRQ_CALLBACK_GPIO,
    .callback.gpio={ .cb=cb, .pin=pin, .edge=edge }
  };
  (void)enqueue_callback(&event);
}

/* Snapshot the head so callbacks which schedule more work cannot keep this
   dispatch pass running indefinitely. Timer generations are checked under
   the same critical-region discipline as time_stop() before the callback runs. */
void irq_callbacks_loop(void) {
  if(in_interrupt_context()){
    log_write("irq_callbacks_loop called in interrupt context\n");
    return;
  }

  __DMB();
  uint8_t stop=callback_head;
  while(callback_tail != stop){
    uint8_t tail=callback_tail;
    irq_callback_event_t event=callback_queue[tail];
    __DMB();
    callback_tail=(uint8_t)((tail+1u) & IRQ_CALLBACK_QUEUE_MASK);

    switch(event.type){
      case IRQ_CALLBACK_TIMER: {
        uint8_t irq_state=0;
        bool current=false;
        app_util_critical_region_enter(&irq_state);
        if(event.callback.timer.queued_count &&
           *event.callback.timer.queued_count){
          (*event.callback.timer.queued_count)--;
        }
        current=event.callback.timer.generation &&
                *event.callback.timer.generation==
                  event.callback.timer.expected_generation;
        app_util_critical_region_exit(irq_state);

        if(current && event.callback.timer.cb){
          event.callback.timer.cb(event.callback.timer.arg);
        }
        break;
      }

      case IRQ_CALLBACK_GPIO:
        if(event.callback.gpio.cb){
          event.callback.gpio.cb(event.callback.gpio.pin, event.callback.gpio.edge);
        }
        break;
    }
  }

  uint32_t overflows=callback_overflows;
  if(overflows != callback_overflows_reported){
    uint32_t dropped=overflows-callback_overflows_reported;
    callback_overflows_reported=overflows;
    log_write("irq: dropped %lu deferred callback(s) (total %lu)\n",
              (unsigned long)dropped, (unsigned long)overflows);
  }
}

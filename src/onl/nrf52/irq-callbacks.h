#ifndef NRF52_IRQ_CALLBACKS_H
#define NRF52_IRQ_CALLBACKS_H

#include <stdint.h>

#include <onx/time.h>
#include <onx/gpio.h>

/* ISR-safe: enqueue only; callbacks run later from irq_callbacks_loop(). */
/* Timer events carry a generation token so time_stop() can invalidate
   callbacks which have expired but have not yet been dispatched. */
bool irq_callbacks_enqueue_timer(time_up_cb cb, void* arg,
                                 volatile uint16_t* generation,
                                 uint16_t expected_generation,
                                 volatile uint8_t* queued_count);
void irq_callbacks_enqueue_gpio(gpio_pin_cb cb, uint8_t pin, uint8_t edge);

#endif

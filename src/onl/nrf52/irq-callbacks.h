#ifndef NRF52_IRQ_CALLBACKS_H
#define NRF52_IRQ_CALLBACKS_H

#include <stdint.h>

#include <onx/time.h>
#include <onx/gpio.h>

/* ISR-safe: enqueue only; callbacks run later from irq_callbacks_loop(). */
void irq_callbacks_enqueue_timer(time_up_cb cb, void* arg);
void irq_callbacks_enqueue_gpio(gpio_pin_cb cb, uint8_t pin, uint8_t edge);

#endif

#ifndef GPIO_H
#define GPIO_H

#include <stdint.h>
#include <stdbool.h>

// mode values in gpio_mode/gpio_mode_cb
#define GPIO_MODE_INPUT           1
#define GPIO_MODE_OUTPUT          2
#define GPIO_MODE_INPUT_PULLUP    3
#define GPIO_MODE_INPUT_PULLDOWN  4

// edge values in gpio_mode_cb
#define GPIO_RISING             1
#define GPIO_FALLING            2
#define GPIO_RISING_AND_FALLING 3

/* Edge callbacks are dispatched by gpio_loop() in main-loop context. */
typedef void (*gpio_pin_cb)(uint8_t, uint8_t); // (pin, edge) (edge: GPIO_RISING, GPIO_FALLING)

void    gpio_init();
void    gpio_mode(      uint8_t pin, uint8_t mode);
void    gpio_mode_cb(   uint8_t pin, uint8_t mode, uint8_t edge, gpio_pin_cb cb);
uint8_t gpio_get(       uint8_t pin);
void    gpio_adc_init(  uint8_t pin, uint8_t channel);
int16_t gpio_adc_read(               uint8_t channel);
void    gpio_set(       uint8_t pin, uint8_t value);
void    gpio_toggle(    uint8_t pin);
int     gpio_touch_read(uint8_t pin);
void    gpio_enable_interrupts();
void    gpio_disable_interrupts();
void    gpio_loop();
void    gpio_show_power_status();
bool    gpio_usb_powered();
void    gpio_sleep();
void    gpio_wake();

#endif


#ifndef TOUCH_H
#define TOUCH_H

#include <stdint.h>
#include <stdbool.h>

bool          touch_init();
void          touch_reset(uint8_t delay);
void          touch_sleep();
void          touch_wake();

#endif

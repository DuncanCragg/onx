#ifndef RANDOM_H
#define RANDOM_H

#include <stdint.h>

#include <lib/items.h>

void    random_init();
uint8_t random_byte();
uint8_t random_ish_byte();

value*  random_uid(char* uid_prefix);
value*  random_device_uid(char* uid_prefix);

#endif

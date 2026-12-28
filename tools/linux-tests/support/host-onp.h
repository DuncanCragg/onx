#ifndef HOST_ONP_H
#define HOST_ONP_H

#include <stdbool.h>
#include <stdint.h>

bool host_onp_receive(const char* packet);
void host_onp_clear_transmissions(void);
uint16_t host_onp_transmission_count(void);
const char* host_onp_transmission(uint16_t index);

#endif

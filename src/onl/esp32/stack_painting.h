#ifndef __STACK_PROBE_H__
#define __STACK_PROBE_H__

#include <stddef.h>
#include <stdint.h>

void stack_probe_init(int core);
void stack_probe_report(int core);
void stack_probe_report_every(uint64_t ms);

#endif

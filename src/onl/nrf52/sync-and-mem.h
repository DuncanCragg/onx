#ifndef SYNC_AND_MEM_H
#define SYNC_AND_MEM_H

#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>

#include <nrf.h>

#define IRAM_ATTR
#define DMA_ATTR

#include <app_util_platform.h>

#define ALIGNED __attribute__((aligned(4)))

#define CRITICAL_SECTION uint32_t

#define CRITICAL_SECTION_INIT(cs) \
    do { (cs) = 0; } while(0)

#define CRITICAL_SECTION_ENTER(cs) \
    do {                            \
        (cs) = __get_PRIMASK();     \
        __disable_irq();            \
    } while(0)

#define CRITICAL_SECTION_EXIT(cs)   \
    do {                            \
        __set_PRIMASK((cs));        \
    } while(0)

#define CRITICAL_SECTION_RETURN(cs,x) \
    do {                              \
        __set_PRIMASK((cs));          \
        return (x);                   \
    } while(0)


static inline bool in_interrupt_context() {
  uint32_t ipsr;
  __asm volatile ("MRS %0, IPSR" : "=r" (ipsr) );
  return ipsr != 0;
}

#endif

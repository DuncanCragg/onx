#ifndef SYNC_AND_MEM_H
#define SYNC_AND_MEM_H

#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>

#include <nrf.h>

#include <app_util_platform.h>

// if any of these linker-fixen actually gets called, we should find out soon enough when
// it hangs there and I debug it...
__attribute__((weak)) void _close() { while (1); }
__attribute__((weak)) void _fstat() { while (1); }
__attribute__((weak)) void _getpid(){ while (1); }
__attribute__((weak)) void _isatty(){ while (1); }
__attribute__((weak)) void _kill()  { while (1); }
__attribute__((weak)) void _lseek() { while (1); }
__attribute__((weak)) void _read()  { while (1); }
__attribute__((weak)) void _write() { while (1); }

#define COMPILER_BARRIER() __asm volatile("" ::: "memory")

#define IRAM_ATTR
#define DMA_ATTR

#define ALIGNED __attribute__((aligned(4)))

#define CRITICAL_SECTION uint8_t

#define CRITICAL_SECTION_INIT(cs)           \
    do { (cs) = 0; } while(0)

#define CRITICAL_SECTION_ENTER(cs)          \
    app_util_critical_region_enter(&(cs))

#define CRITICAL_SECTION_EXIT(cs)           \
    app_util_critical_region_exit(cs)

#define CRITICAL_SECTION_RETURN(cs,x)       \
    do {                                    \
        app_util_critical_region_exit(cs);  \
        return (x);                         \
    } while(0)


static inline bool in_interrupt_context() {
  uint32_t ipsr;
  __asm volatile ("MRS %0, IPSR" : "=r" (ipsr) );
  return ipsr != 0;
}

#endif

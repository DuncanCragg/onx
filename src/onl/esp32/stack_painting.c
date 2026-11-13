
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "stack_painting.h"

#include <onx/time.h>
#include <onx/log.h>

#define PAINT_WORD   0xA5A5A5A5u
#define PROBE_DEPTH 4096

static volatile uint32_t *s_lo[2], *s_hi[2];

void stack_probe_init(int core) {
  uintptr_t sp = ((uintptr_t)__builtin_frame_address(0) - 256) & ~3u; /* skip our own frame */
  s_hi[core] = (volatile uint32_t *)sp;
  s_lo[core] = (volatile uint32_t *)(sp - PROBE_DEPTH);
  for(volatile uint32_t *w = s_lo[core]; w < s_hi[core]; w++){
    *w = PAINT_WORD;
  }
}

void stack_probe_report(int core) {
  volatile uint32_t *w = s_lo[core];
  while(w < s_hi[core] && *w == PAINT_WORD) w++;
  log_write("core %d: reached %u of %u bytes below SP at init\n", core,
            (unsigned)((uintptr_t)s_hi[core] - (uintptr_t)w), PROBE_DEPTH);
}

void stack_probe_report_every(uint64_t every_ms){
  static uint64_t last_report = 0;
  uint64_t time_now = time_ms();
  if(time_now > last_report + every_ms){
    stack_probe_report(0);
    stack_probe_report(1);
    last_report = time_now;
  }
}




















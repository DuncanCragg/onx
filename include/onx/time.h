#ifndef TIME_H
#define TIME_H

#include <stdint.h>
#include <stdbool.h>

#define TIME_BLOCK_START \
  { \
  uint64_t time_block_start=time_us(); \
  static uint64_t time_block_last_logged = 0;

#define TIME_BLOCK_END(s,t) \
  uint64_t time_block_end=time_us(); \
  if(time_block_end - time_block_last_logged > 1000 * (t)){ \
    uint64_t time_block_us=(time_block_end - time_block_start); \
    float time_block_fps = 1000000.0f / time_block_us; \
    log_write("time (%s): %lldms %.1ffps\n", (s), time_block_us/1000, time_block_fps); \
    time_block_last_logged = time_block_end; \
  } \
  }

void     time_init();
void     time_init_set(uint64_t es);

uint32_t time_s();  // seconds since startup
uint64_t time_ms(); // ms since startup
uint64_t time_us(); // us since startup

void     time_delay_ms(uint32_t ms);
void     time_delay_us(uint32_t us);

void     time_es_set(uint64_t es); // set current epoch seconds
uint64_t time_es();                // Unix epoch seconds

/* Timer callback context is platform-specific. ESP32 ISR-dispatch callbacks
 * run in interrupt context: no allocation/free, logging, blocking, or
 * non-ISR-safe peripheral/application calls. Add IRAM_ATTR when required by
 * the SDK configuration. Platforms that defer callbacks dispatch them from
 * normal execution via irq_callbacks_loop(). */
typedef void (*time_up_cb)(void* arg);

/* Return an opaque non-zero timer handle, or 0 if creation fails or is
 * unsupported on this platform. Handles must not be decoded by callers. */
uint16_t time_tick(time_up_cb cb, void* arg, uint32_t every_ms);
uint16_t time_once(time_up_cb cb, void* arg, uint32_t after_ms);

/* Cancel an outstanding timer. On deferred-callback platforms this also
 * invalidates callbacks already queued but not yet dispatched. */
bool     time_stop(uint16_t id);

#endif

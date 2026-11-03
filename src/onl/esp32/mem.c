
#include <assert.h>
#include <stdint.h>
#include <string.h>

#include <sdkconfig.h>

#include <esp_err.h>
#include <esp_cache.h>
#include <esp_private/esp_cache_private.h>
#include <esp_heap_caps_init.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_psram.h>

#include <onx/log.h>
#include <onx/mem.h>

#ifndef LOG_MEM
#define LOG_MEM 0
#endif

#ifndef MEM_DEBUG
#define MEM_DEBUG 1
#endif

void* mem_alloc_fl(char* func, int line, size_t n) {
  if(!n) return 0;
  void* p=calloc(1,n);
  if(LOG_MEM) log_write("mem_alloc   %p %lu %s:%d\n", p, n, func, line);
  return p;
}

void mem_free_fl(char* func, int line, void* p) {
  if(!p) return;
  if(LOG_MEM) log_write("mem_free    %p %lu %s:%d\n", p, (size_t)0, func, line);
#if MEM_DEBUG
  if(p) assert(esp_ptr_internal(p) || esp_ptr_external_ram(p));
#endif
  heap_caps_free(p);
}

char* mem_strdup_fl(char* func, int line, const char* s) {
  if(!s) return 0;
  size_t n=strlen(s)+1;
  void* p=malloc(n);
  if(p) memcpy(p,s,n);
  if(LOG_MEM) log_write("mem_strdup  %p %lu [%.20s] %s:%d\n", p, n, p, func, line);
  return (char*)p;
}

void mem_freestr_fl(char* func, int line, char* p) {
  if(!p) return;
  if(LOG_MEM) log_write("mem_freestr %p %lu [%.20s] %s:%d\n", p, strlen(p)+1, p, func, line);
  free(p);
}

void mem_strncpy(char* dst, const char* src, size_t count) {
  if(count < 1) return;
  strncpy(dst, src, count);
  dst[count-1] = 0;
}

//uint32_t lfb = heap_caps_get_largest_free_block(MALLOC_CAP_DMA);
//uint32_t fsz = heap_caps_get_free_size(MALLOC_CAP_DMA);
//log_write("DMA SRAM: largest free block %ld; free size %ld\n", lfb, fsz);

uint32_t mem_used(){
  return 0;
}

void mem_show_allocated(bool clear){
}


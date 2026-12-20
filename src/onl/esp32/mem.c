
#include <assert.h>
#include <stdint.h>
#include <string.h>

#include <sdkconfig.h>

#include <heap_memory_layout.h>

#include <esp_err.h>
#include <esp_cache.h>
#include <esp_private/esp_cache_private.h>
#include <esp_heap_caps_init.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_psram.h>

#include <onx/boot.h>
#include <onx/time.h>
#include <onx/log.h>

#include <onx/mem.h>
#include "sync-and-mem.h"

#ifndef LOG_MEM
#define LOG_MEM 0
#endif

#ifndef MEM_DEBUG
#define MEM_DEBUG 0
#endif

#define ALIGN_UP(x, a) (((x) + ((a) - 1)) & ~((size_t)(a) - 1))

extern char _heap_start_high;

static bool find_main_ram_region(intptr_t* start_ram, intptr_t* end_ram){

  size_t n = soc_get_available_memory_region_max_count();
  soc_memory_region_t regions[n];
  n = soc_get_available_memory_regions(regions);

  intptr_t hs = (intptr_t)&_heap_start_high;
  for (size_t i = 0; i < n; i++) {
      intptr_t rs = regions[i].start;
      intptr_t re = rs + regions[i].size;
      if (rs <= hs && hs < re) {
          for (size_t j = i + 1; j < n; j++) {
              if (regions[j].start == re && regions[j].type == regions[i].type) {
                  re += regions[j].size;
              }
          }
          intptr_t s = (rs > hs) ? rs : hs;
          s = (s + 127) & ~(intptr_t)127;
          intptr_t e = (re - 128) & ~(intptr_t)127;
          if (e <= s || (e - s) < 64 * 1024) {
              printf("!!!! mem region assignment error: %d\n", (e - s));
              return false;
          }
          *start_ram = s;
          *end_ram   = e;
          return true;
      }
  }
  printf("!!!! mem region assignment error: no region found\n");
  return false;
}

static void stack_paint_init(int core);

void mem_init(){

  uint32_t core_id = boot_core_id();

  stack_paint_init(core_id);

; if(core_id != 0) return;

  intptr_t start_ram, end_ram;

  bool ok = find_main_ram_region(&start_ram, &end_ram);
  assert(ok);

  register uintptr_t sp asm("sp");
  assert(sp < start_ram || sp >= end_ram); // this is just core 0 REVISIT

  esp_err_t r = heap_caps_add_region(start_ram, end_ram);

  log_write("heap_caps_add_region(%p, %p): %s\n", start_ram, end_ram, esp_err_to_name(r));
}

static uint32_t irq_mem_violations_count=0;

static void note_irq_mem_violation(void) {
    __atomic_fetch_add(&irq_mem_violations_count, 1u, __ATOMIC_RELAXED);
}

uint32_t mem_irq_violations(void) {
    return __atomic_load_n(&irq_mem_violations_count, __ATOMIC_RELAXED);
}

static inline uint32_t region_cap(mem_region_t region)
{
    return (region == MEM_PSRAM) ? MALLOC_CAP_SPIRAM : MALLOC_CAP_INTERNAL;
}

/* Lazily cached. Racy first-use writes are idempotent, so benign. */
static size_t s_line[2];

size_t mem_cache_line(mem_region_t region)
{
    if ((unsigned)region > MEM_PSRAM) return 0;
    size_t v = s_line[region];
    if (v == 0) {
        size_t a = 0;
        if (esp_cache_get_alignment(region_cap(region), &a) != ESP_OK || a == 0) {
            a = (region == MEM_PSRAM) ? 128 : 64;   /* conservative fallback */
        }
        s_line[region] = v = a;
    }
    return v;
}

size_t mem_padded_size(mem_region_t region, size_t n)
{
    size_t line = mem_cache_line(region);
    return line ? ALIGN_UP(n, line) : n;
}

void *mem_alloc_conf(size_t size, mem_region_t region, size_t align, uint32_t flags)
{
    if (size && in_interrupt_context()) { note_irq_mem_violation(); return NULL; }
    if (size == 0 || (unsigned)region > MEM_PSRAM) return NULL;
    if (align && (align & (align - 1))) return NULL;   /* power of 2 only */

    uint32_t caps = MALLOC_CAP_8BIT | region_cap(region);

    if (flags & MEM_F_DMA) {
        caps |= MALLOC_CAP_DMA;
        flags |= MEM_F_CACHE_ALIGN;
    }

    if (flags & MEM_F_CACHE_ALIGN) {
        size_t line = mem_cache_line(region);
        if (align < line) align = line;
        if (size > SIZE_MAX - (line - 1)) return NULL;  /* overflow */
        size = ALIGN_UP(size, line);
    }

    void *p = align ? heap_caps_aligned_alloc(align, size, caps)
                    : heap_caps_malloc(size, caps);
    if (!p) return NULL;

    if (flags & MEM_F_ZERO) {
        memset(p, 0, size);
        /* Zeros must reach memory before DMA sees the buffer. */
        if (flags & MEM_F_DMA) {
            (void)esp_cache_msync(p, size,
                ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
        }
    }
    return p;
}

void* mem_alloc_fl(char* func, int line, size_t n) {
  if(!n) return 0;
  void* p=mem_alloc_zero(n);
  if(LOG_MEM) log_write("mem_alloc   %p %u %s:%d\n", p, n, func, line);
  return p;
}

void mem_free_fl(char* func, int line, void* p) {
  if(!p) return;
  if(in_interrupt_context()) { note_irq_mem_violation(); return; }
  if(LOG_MEM) log_write("mem_free    %p %u %s:%d\n", p, (size_t)0, func, line);
#if MEM_DEBUG
  if(p) assert(esp_ptr_internal(p) || esp_ptr_external_ram(p));
#endif
  heap_caps_free(p);
}

char* mem_strdup_fl(char* func, int line, const char* s) {
  if(!s) return 0;
  size_t n=strlen(s)+1;
  void* p=mem_alloc_gen(n);
  if(p) memcpy(p,s,n);
  if(LOG_MEM) log_write("mem_strdup  %p %u [%.20s] %s:%d\n", p, n, (char*)p, func, line);
  return (char*)p;
}

void mem_freestr_fl(char* func, int line, char* p) {
  if(!p) return;
  if(in_interrupt_context()) { note_irq_mem_violation(); return; }
  if(LOG_MEM) log_write("mem_freestr %p %u [%.20s] %s:%d\n", p, strlen(p)+1, p, func, line);
#if MEM_DEBUG
  if(p) assert(esp_ptr_internal(p) || esp_ptr_external_ram(p));
#endif
  heap_caps_free(p);
}

void mem_strncpy(char* dst, const char* src, size_t count) {
  if(count < 1) return;
  strncpy(dst, src, count);
  dst[count-1] = 0;
}

int mem_cache_writeback(void *p, size_t n)
{
    return esp_cache_msync(p, n,
        ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_TYPE_DATA) == ESP_OK ? 0 : -1;
}

int mem_cache_invalidate(void *p, size_t n)
{
    return esp_cache_msync(p, n,
        ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_DATA) == ESP_OK ? 0 : -1;
}

void mem_get_stats(mem_region_t region, mem_stats_t *o)
{
    memset(o, 0, sizeof *o);
    if ((unsigned)region > MEM_PSRAM) return;
    multi_heap_info_t i;
    heap_caps_get_info(&i, MALLOC_CAP_8BIT | region_cap(region));
    o->free          = i.total_free_bytes;
    o->total         = i.total_free_bytes + i.total_allocated_bytes;
    o->largest_free  = i.largest_free_block;
    o->min_free_ever = i.minimum_free_bytes;
}

int mem_region_of(const void *p, mem_region_t *out)
{
    if (esp_ptr_external_ram(p)) { *out = MEM_PSRAM; return 0; }
    if (esp_ptr_internal(p))     { *out = MEM_SRAM;  return 0; }
    return -1;
}

uint32_t mem_used(){
  mem_stats_t s;
  mem_get_stats(MEM_SRAM, &s);
  // log_write("mem used %f%%\n", 100.0 * (float)(s.total - s.free) / (float)s.total);
  return (s.total - s.free);
}

static void probe_caps(void) {
  for (int b = 0; b < 32; b++) {
    uint32_t cap = 1u << b;
    size_t free_b = heap_caps_get_free_size(cap | MALLOC_CAP_INTERNAL);
    if(free_b) {
      log_write("bit %2d (0x%08x): free=%u largest=%u\n",
                 b, (unsigned)cap,
                (unsigned)free_b,
                (unsigned)heap_caps_get_largest_free_block(cap | MALLOC_CAP_INTERNAL));
    }
  }
}

static void print_region(const char *name, uint32_t caps){
  multi_heap_info_t i;
  heap_caps_get_info(&i, caps);
  log_write("%-8s free=%7u largest=%7u min_free=%7u used=%7u\n",
             name, i.total_free_bytes, i.largest_free_block,
             i.minimum_free_bytes, i.total_allocated_bytes);
}

void mem_show_all_region_stats(char* where) {

  log_write("------------ mem stats %s -------\n", where);

  log_write("INTERNAL\n"); heap_caps_print_heap_info(MALLOC_CAP_INTERNAL);
//log_write("DMA\n");      heap_caps_print_heap_info(MALLOC_CAP_DMA);
//log_write("SIMD\n");     heap_caps_print_heap_info(MALLOC_CAP_SIMD);
//log_write("DEFAULT\n");  heap_caps_print_heap_info(MALLOC_CAP_DEFAULT);
//log_write("32BIT\n");    heap_caps_print_heap_info(MALLOC_CAP_32BIT);
//log_write("8BIT\n");     heap_caps_print_heap_info(MALLOC_CAP_8BIT);
//log_write("EXEC\n");     heap_caps_print_heap_info(MALLOC_CAP_EXEC);

  log_write("\n");
//probe_caps();
//log_write("\n");

//uint32_t lfb = heap_caps_get_largest_free_block(MALLOC_CAP_DMA);
//uint32_t fsz = heap_caps_get_free_size(MALLOC_CAP_DMA);
//log_write("DMA SRAM: largest free block %ld; free size %ld\n\n", lfb, fsz);

  print_region("internal", MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  print_region("dma",      MALLOC_CAP_DMA);
  print_region("psram",    MALLOC_CAP_SPIRAM);
}

void mem_show_allocated(bool clear){
  mem_show_all_region_stats("mem_show_allocated() call");
}

#define PAINT_WORD   0xA5A5A5A5u
#define PROBE_DEPTH 4096

static volatile uint32_t *s_lo[2], *s_hi[2];

static void stack_paint_init(int core) {
  uintptr_t sp = ((uintptr_t)__builtin_frame_address(0) - 256) & ~3u; /* skip our own frame */
  s_hi[core] = (volatile uint32_t *)sp;
  s_lo[core] = (volatile uint32_t *)(sp - PROBE_DEPTH);
  for(volatile uint32_t *w = s_lo[core]; w < s_hi[core]; w++){
    *w = PAINT_WORD;
  }
}

static void stack_paint_report(int core) {
  volatile uint32_t *w = s_lo[core];
  while(w < s_hi[core] && *w == PAINT_WORD) w++;
  log_write("core %d: reached %u of %u bytes below SP at init\n", core,
            (unsigned)((uintptr_t)s_hi[core] - (uintptr_t)w), PROBE_DEPTH);
}

void mem_report_every(uint64_t every_ms){
  static uint64_t last_report = 0;
  uint64_t time_now = time_ms();
  if(time_now > last_report + every_ms){
    mem_show_all_region_stats("report-every");
    stack_paint_report(0);
    stack_paint_report(1);
    last_report = time_now;
  }
}



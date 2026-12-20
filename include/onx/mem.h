#ifndef MEM_H
#define MEM_H

#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>

void    mem_init();

void*   mem_alloc_fl(  char* func, int line, size_t n);
void    mem_free_fl(   char* func, int line, void* p);
char*   mem_strdup_fl( char* func, int line, const char* s);
void    mem_freestr_fl(char* func, int line, char* s);

#define mem_alloc(s)   mem_alloc_fl(  (char*)__FUNCTION__, __LINE__, s)
#define mem_alloc_p(s) mem_alloc_fl(  func, line, s)
#define mem_free(s)    mem_free_fl(   (char*)__FUNCTION__, __LINE__, s)
#define mem_strdup(s)  mem_strdup_fl ((char*)__FUNCTION__, __LINE__, s)
#define mem_freestr(s) mem_freestr_fl((char*)__FUNCTION__, __LINE__, s)

void    mem_strncpy(char* dst, const char* src, size_t count);

extern bool mem_fillin_up;

/* Number of allocation/free attempts rejected in interrupt context. */
uint32_t mem_irq_violations(void);

uint32_t mem_used();
void     mem_show_allocated(bool clear);
void     mem_report_every(uint64_t ms);

/*  DMA / CACHE_ALIGN allocations are aligned AND size-padded to the cache
 *  line of the chosen region, so mem_cache_* ranges never touch a neighbour.
 */

// region arg values:
typedef enum {
    MEM_SRAM  = 0,   /* internal RAM (L2MEM on P4, RAM on nRF52) */
    MEM_PSRAM = 1,   /* external RAM; NULL on targets without it */
} mem_region_t;

// flags arg values:
#define MEM_F_DMA         (1u << 0)  /* reachable by DMA; forces MEM_F_CACHE_ALIGN */
#define MEM_F_ZERO        (1u << 1)  /* zero-filled (written back to memory if DMA) */
#define MEM_F_CACHE_ALIGN (1u << 2)  /* align + pad to cache line, min "align" arg is cache aligned */

/* mem alloc with fine-grained config of properties. */
/* align = 0 means "default"; must be a power of 2; min is cache aligned if MEM_F_CACHE_ALIGN set. */
void *mem_alloc_conf(size_t size, mem_region_t region, size_t align, uint32_t flags);

// some common cases:
// mem_alloc_gen:  similar to malloc
// mem_alloc_zero: similar to calloc in that it zeroes the mem
static inline void* mem_alloc_gen(size_t n){   return mem_alloc_conf(n, MEM_SRAM,  0, 0);                 }
static inline void* mem_alloc_zero(size_t n){  return mem_alloc_conf(n, MEM_SRAM,  0, MEM_F_ZERO);        }
static inline void* mem_alloc_align(size_t n){ return mem_alloc_conf(n, MEM_SRAM,  0, MEM_F_CACHE_ALIGN); }
static inline void* mem_alloc_dma(size_t n){   return mem_alloc_conf(n, MEM_SRAM,  0, MEM_F_DMA);         }
static inline void* mem_alloc_psram(size_t n){ return mem_alloc_conf(n, MEM_PSRAM, 0, MEM_F_DMA); }

/* 0 if the region has no data cache */
size_t mem_cache_line(mem_region_t region);

/* Size you must use for cache ops on a DMA/CACHE_ALIGN buffer of n bytes. */
size_t mem_padded_size(mem_region_t region, size_t n);

/*
 * Cache maintenance. Pointer and length must be line-aligned; allocations
 * made with MEM_F_DMA / MEM_F_CACHE_ALIGN satisfy this if you use
 * mem_padded_size(). Return 0 on success, nonzero on failure. No-ops on nRF52.
 *   writeback:  CPU wrote, DMA will read   (e.g. before starting DSI scanout)
 *   invalidate: DMA wrote, CPU will read
 */
int mem_cache_writeback(void *p, size_t n);
int mem_cache_invalidate(void *p, size_t n);

/* Introspection */
typedef struct {
    size_t total;
    size_t free;
    size_t largest_free;
    size_t min_free_ever;
} mem_stats_t;

void mem_get_stats(mem_region_t region, mem_stats_t* out);

/* Which region a pointer is in; returns 0 and sets *out, or -1 if neither. */
int mem_region_of(const void *p, mem_region_t* out);

void mem_show_all_region_stats(char* where);

#endif

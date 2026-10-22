
#include <string.h>
#include <limits.h>

#include "esp_heap_caps.h"
#include "g2d.h"

#include "g2d-rowcache.h"

#ifndef G2D_CACHE_ROWS
#define G2D_CACHE_ROWS 16
#endif

/* Each cache slot starts on a 64-byte boundary. This is not required by
 * memcpy, but avoids awkward slot alignment and is inexpensive here. */
#define G2D_CACHE_ALIGNMENT 64u

#if G2D_CACHE_ROWS < 1 || G2D_CACHE_ROWS > INT16_MAX
#error "G2D_CACHE_ROWS must be between 1 and INT16_MAX"
#endif

typedef struct {
    int32_t  y;       /* Source row; -1 means invalid. */
    uint32_t age;     /* Last-use timestamp for LRU. */
} g2d_cache_slot_t;

static const uint8_t *s_texture;
static uint16_t s_width;
static uint16_t s_height;
static size_t s_stride;
static size_t s_row_bytes;
static size_t s_slot_stride;

static uint8_t *s_cache_mem;
static int16_t *s_row_to_slot;
static g2d_cache_slot_t s_slots[G2D_CACHE_ROWS];

static uint32_t s_age_clock;
static uint32_t s_hits;
static uint32_t s_misses;
static bool s_ready;

static size_t align_up_size(size_t value, size_t alignment)
{
    return ((value + alignment - 1u) / alignment) * alignment;
}

/* Return the next LRU timestamp. Renormalise on 32-bit wraparound. */
static uint32_t next_age(void)
{
    if (s_age_clock == UINT32_MAX) {
        uint32_t min_age = UINT32_MAX;
        bool any = false;

        for (int i = 0; i < G2D_CACHE_ROWS; ++i) {
            if (s_slots[i].y >= 0) {
                if (s_slots[i].age < min_age)
                    min_age = s_slots[i].age;
                any = true;
            }
        }

        if (!any)
            min_age = 0;

        s_age_clock = 0;
        for (int i = 0; i < G2D_CACHE_ROWS; ++i) {
            if (s_slots[i].y >= 0) {
                s_slots[i].age -= min_age;
                if (s_slots[i].age > s_age_clock)
                    s_age_clock = s_slots[i].age;
            }
        }
    }

    return ++s_age_clock;
}

static void invalidate_all_rows(void)
{
    if (s_row_to_slot) {
        for (uint16_t y = 0; y < s_height; ++y)
            s_row_to_slot[y] = -1;
    }

    for (int i = 0; i < G2D_CACHE_ROWS; ++i) {
        s_slots[i].y = -1;
        s_slots[i].age = 0;
    }

    s_age_clock = 0;
}

esp_err_t g2d_rowcache_init(
    const uint8_t *texture,
    uint16_t width,
    uint16_t height,
    size_t stride_bytes)
{
    if (!texture || width == 0 || height == 0 ||
        stride_bytes < (size_t)width * 3u) {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_ready || s_cache_mem || s_row_to_slot)
        return ESP_ERR_INVALID_STATE;

    s_texture = texture;
    s_width = width;
    s_height = height;
    s_stride = stride_bytes;
    s_row_bytes = (size_t)width * 3u;
    s_slot_stride = align_up_size(s_row_bytes, G2D_CACHE_ALIGNMENT);

    s_cache_mem = heap_caps_aligned_calloc(
        G2D_CACHE_ALIGNMENT,
        1,
        (size_t)G2D_CACHE_ROWS * s_slot_stride,
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

    if (!s_cache_mem)
        goto no_mem;

    s_row_to_slot = heap_caps_malloc(
        (size_t)height * sizeof(*s_row_to_slot),
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

    if (!s_row_to_slot)
        goto no_mem;

    invalidate_all_rows();
    s_hits = 0;
    s_misses = 0;

    s_ready = true;
    return ESP_OK;

no_mem:
    if (s_row_to_slot) {
        heap_caps_free(s_row_to_slot);
        s_row_to_slot = NULL;
    }
    if (s_cache_mem) {
        heap_caps_free(s_cache_mem);
        s_cache_mem = NULL;
    }

    s_texture = NULL;
    s_width = 0;
    s_height = 0;
    s_stride = 0;
    s_row_bytes = 0;
    s_slot_stride = 0;
    return ESP_ERR_NO_MEM;
}

esp_err_t g2d_rowcache_source_updated(void)
{
    if (!s_ready)
        return ESP_ERR_INVALID_STATE;

    /* No esp_cache_msync() is required for CPU writes followed by CPU reads.
     * All cached copies are invalidated because the source may have changed. */
    invalidate_all_rows();
    return ESP_OK;
}

const uint8_t *g2d_rowcache_get(uint16_t y)
{
    if (!s_ready || y >= s_height)
        return NULL;

    /* O(1) cache-hit lookup: source row -> cache slot. */
    const int16_t cached_slot = s_row_to_slot[y];
    if (cached_slot >= 0) {
        const int slot = cached_slot;
        ++s_hits;
        // s_slots[slot].age = next_age();
        return s_cache_mem + (size_t)slot * s_slot_stride;
    }

    ++s_misses;

    /* Use a free slot first. */
    int victim = -1;
    for (int i = 0; i < G2D_CACHE_ROWS; ++i) {
        if (s_slots[i].y < 0) {
            victim = i;
            break;
        }
    }

    /* Otherwise evict the least recently used slot. */
    if (victim < 0) {
        uint32_t oldest_age = UINT32_MAX;
        for (int i = 0; i < G2D_CACHE_ROWS; ++i) {
            if (s_slots[i].age < oldest_age) {
                oldest_age = s_slots[i].age;
                victim = i;
            }
        }
    }

    if (victim < 0)
        return NULL; /* Defensive; should be unreachable. */

    const int32_t old_y = s_slots[victim].y;
    if (old_y >= 0 && (uint32_t)old_y < s_height)
        s_row_to_slot[old_y] = -1;

    uint8_t *dst = s_cache_mem + (size_t)victim * s_slot_stride;
    const uint8_t *src = s_texture + (size_t)y * s_stride;

    /* CPU memcpy is deliberately used: tests showed it outperformed
     * per-row asynchronous DMA plus a completion wait on this workload. */
    memcpy(dst, src, s_row_bytes);

    /* Publish the mapping only after the copy has completed. */
    s_slots[victim].y = (int32_t)y;
    s_slots[victim].age = next_age();
    s_row_to_slot[y] = (int16_t)victim;

    return dst;
}

void g2d_rowcache_get_stats(uint32_t *hits, uint32_t *misses)
{
    if (hits)
        *hits = s_hits;
    if (misses)
        *misses = s_misses;
}



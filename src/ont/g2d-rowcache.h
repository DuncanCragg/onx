#ifndef G2D_ROWCACHE_H
#define G2D_ROWCACHE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include <esp_err.h>

/* Initialise once, after allocating the full 2D texture in PSRAM. */
esp_err_t g2d_rowcache_init(const uint8_t *texture, uint16_t width, uint16_t height, size_t stride_bytes);

/* Call after CPU rendering modifies the source texture. No cache writeback
 * is needed here: both the renderer and the cache copy run on the CPU. */
esp_err_t g2d_rowcache_source_updated();

/* Return a pointer to a cached RGB888/BGR888 row, or NULL on invalid input.
 * The pointer is intended for immediate use by the single rendering task;
 * later cache misses may evict that row. */
const uint8_t* g2d_rowcache_get(uint16_t y);

void g2d_rowcache_get_stats(uint32_t *hits, uint32_t *misses);

#endif

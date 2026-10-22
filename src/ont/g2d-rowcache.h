#ifndef G2D_ROWCACHE_H
#define G2D_ROWCACHE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include <esp_err.h>

esp_err_t      g2d_rowcache_init(const uint8_t *texture, uint16_t width, uint16_t height, size_t stride_bytes);
const uint8_t* g2d_rowcache_get(uint16_t y);

#endif

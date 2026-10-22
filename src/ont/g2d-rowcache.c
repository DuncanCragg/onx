
#include "g2d-rowcache.h"

#include <string.h>
#include "esp_heap_caps.h"

#define G2D_CACHE_ALIGNMENT 64u

static const uint8_t *s_texture;
static uint16_t s_height;
static size_t s_stride;
static size_t s_row_bytes;
static uint8_t *s_line;
static bool s_ready;

esp_err_t g2d_rowcache_init(const uint8_t *texture, uint16_t width, uint16_t height, size_t stride_bytes) {

    if (!texture || width == 0 || height == 0 || stride_bytes < (size_t)width * 3u) {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_ready || s_line) return ESP_ERR_INVALID_STATE;

    s_row_bytes = (size_t)width * 3u;

    s_line = heap_caps_aligned_calloc( G2D_CACHE_ALIGNMENT, 1, s_row_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_line) {
        s_row_bytes = 0;
        return ESP_ERR_NO_MEM;
    }
    s_texture = texture;
    s_height = height;
    s_stride = stride_bytes;
    s_ready = true;

    return ESP_OK;
}

const uint8_t* g2d_rowcache_get(uint16_t y){

    if(!s_ready || y >= s_height) return NULL;
    memcpy(s_line, s_texture + (size_t)y * s_stride, s_row_bytes);
    return s_line;
}



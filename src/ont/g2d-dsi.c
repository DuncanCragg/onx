
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

#include <mathlib.h>
#include <g3d.h>
#include <g2d.h>
#include <g2d-internal.h>

#include <font57.h>

#include <hal/cache_ll.h>
#include <hal/cache_hal.h>

#include <esp_cache.h>
#include <esp_heap_caps_init.h>
#include <esp_heap_caps.h> // esp!!!

#include "g2d-rowcache.h"

#include <onx/log.h>
#include <onx/mem.h>
#include <onx/dsi.h>

// ---------------------------------

extern uint16_t screen_width;  // 1280
extern uint16_t screen_height; //  800

#define DO_G3D

#define G2D_BPP              3

#ifdef DO_G3D

#ifdef G2D_USE_PSRAM
#define G2D_WIDTH            640
#define G2D_HEIGHT           360
#else
#define G2D_WIDTH            240
#define G2D_HEIGHT           280
#endif
#define G2D_BUF_SIZE        (G2D_WIDTH * G2D_HEIGHT * G2D_BPP)

#define G3D_WIDTH            640
#define G3D_HEIGHT           360
#define G3D_LINES_PER_CHUNK  24
#define G3D_STRIDE_BYTES    (G3D_WIDTH * G2D_BPP)
#define G3D_BUF_SIZE        (G3D_WIDTH * G3D_LINES_PER_CHUNK * G2D_BPP)

#else

#define G2D_WIDTH            640
#define G2D_HEIGHT           360
#define G2D_LINES_PER_CHUNK  24
#define G2D_BUF_SIZE        (G2D_WIDTH * G2D_LINES_PER_CHUNK * G2D_BPP)

#endif

uint16_t g2d_width  = G2D_WIDTH;
uint16_t g2d_height = G2D_HEIGHT;

#ifdef DO_G3D
uint16_t g3d_width  = G3D_WIDTH;
uint16_t g3d_height = G3D_HEIGHT;
#endif

#ifdef G2D_USE_PSRAM
uint8_t* g2d_buf = 0;
#else
DMA_ATTR        uint8_t g2d_buf[G2D_BUF_SIZE] __attribute__((aligned(64)));
#endif
#ifdef DO_G3D
DMA_ATTR static uint8_t g3d_buf[G3D_BUF_SIZE] __attribute__((aligned(64)));
#endif

static uint8_t* g2d_target = 0;
static uint16_t g2d_target_first_y = 0;
static uint16_t g2d_target_rows = 0;
static uint32_t g2d_target_stride_bytes = 0;

void g2d_init() {
  // call dsi init from here! REVISIT
#ifdef G2D_USE_PSRAM
  uint32_t alignment = cache_hal_get_cache_line_size(CACHE_LL_LEVEL_EXT_MEM, CACHE_TYPE_DATA);
  g2d_buf = heap_caps_aligned_calloc(alignment, 1, G2D_BUF_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if(!g2d_buf) log_write("couldn't alloc g2d_buf of %d\n", G2D_BUF_SIZE);
  esp_err_t err = g2d_rowcache_init(g2d_buf, g2d_width, g2d_height, (size_t)g2d_width * 3u);
  if (err != ESP_OK) {
    log_write("g2d_rowcache_init() failed: %s\n", esp_err_to_name(err));
  }
#endif
}

void g2d_clear_screen() {
  // memset(g3d_buf, 0x00, G3D_BUF_SIZE);
}

void g2d_internal_render() {

  TIME_BLOCK_START

#ifdef DO_G3D

  g2d_render_rows(0, g2d_height, g2d_width * 3, g2d_buf);

  esp_err_t err = g2d_rowcache_source_updated();
  if (err != ESP_OK) {
    log_write("g2d_rowcache_source_updated() failed: %s\n", esp_err_to_name(err));
  }

  static float angle = 0.0; angle += 0.01f;

  for (uint16_t y = 0; y < g3d_height; y += G3D_LINES_PER_CHUNK) {

      uint16_t rows = g3d_height - y;

      if (rows > G3D_LINES_PER_CHUNK)
          rows = G3D_LINES_PER_CHUNK;

      g3d_draw_frame_rows(g3d_buf, G3D_STRIDE_BYTES, angle, y, rows);

      dsi_draw_bitmap(g3d_buf, 0, y, g3d_width, rows, 300 * 128);
  }

  uint32_t hits, misses;
  g2d_rowcache_get_stats(&hits, &misses);
  log_write("UI row cache: %lu hits, %lu misses\n", (unsigned long)hits, (unsigned long)misses);

#else

  for (uint16_t y = 0; y < g2d_height; y += G2D_LINES_PER_CHUNK) {

      uint16_t rows = g2d_height - y;

      if (rows > G2D_LINES_PER_CHUNK)
          rows = G2D_LINES_PER_CHUNK;

      g2d_render_rows(y, rows, g2d_width * 3, g2d_buf);

      dsi_draw_bitmap(g2d_buf, 0, y, g2d_width, rows, 300 * 128);
  }
#endif

  TIME_BLOCK_END("g2d_render")
}

static void set_pixel(uint16_t x, uint16_t y, uint8_t r, uint8_t g, uint8_t b){

    if (g2d_target == NULL) return;

    if (x >= G2D_WIDTH || y >= G2D_HEIGHT) return;

    if (y < g2d_target_first_y) return;

    if ((uint32_t)y >=
        (uint32_t)g2d_target_first_y + g2d_target_rows)
        return;

    const uint32_t local_y = (uint32_t)y - g2d_target_first_y;

    const size_t i =
        (size_t)local_y * g2d_target_stride_bytes +
        (size_t)x * G2D_BPP;

    if ((size_t)x * G2D_BPP + 2 >= g2d_target_stride_bytes)
        return;

    g2d_target[i + 0] = b;
    g2d_target[i + 1] = g;
    g2d_target[i + 2] = r;
}

// rect up to but not including cxbr / cybr
void g2d_internal_rectangle(uint16_t cxtl, uint16_t cytl,
                            uint16_t cxbr, uint16_t cybr,
                            uint16_t colour){

  uint8_t r = RGB565_TO_R(colour);
  uint8_t g = RGB565_TO_G(colour);
  uint8_t b = RGB565_TO_B(colour);

  for(uint16_t py = cytl; py < cybr; py++){
    for(uint16_t px = cxtl; px < cxbr; px++){
      set_pixel(px,py, r,g,b);
    }
  }
}

void g2d_internal_text(
    int16_t ox,
    int16_t oy,
    uint16_t cxtl,
    uint16_t cytl,
    uint16_t cxbr,
    uint16_t cybr,
    char *text,
    uint16_t colour,
    uint8_t size
) {
    if (text == NULL || size == 0)
        return;

    uint8_t r = RGB565_TO_R(colour);
    uint8_t g = RGB565_TO_G(colour);
    uint8_t b = RGB565_TO_B(colour);

    const size_t text_length = strlen(text);

    for (size_t p = 0; p < text_length; p++) {
        int32_t xx = (int32_t)ox + (int32_t)p * 6 * size;

        unsigned char c = (unsigned char)text[p];

        if (c < 32 || c >= 127)
            c = ' ';

        for (uint8_t i = 0; i < 6; i++) {
            uint8_t line = (i < 5) ? font57[c * 5 + i] : 0;

            int32_t rx = xx + (int32_t)i * size;
            int32_t rx_end = rx + size;

            /* Skip only if the scaled pixel is completely clipped. */
            if (rx_end <= cxtl || rx >= cxbr)
                continue;

            int32_t px_start = (rx < cxtl) ? cxtl : rx;
            int32_t px_end = (rx_end > cxbr) ? cxbr : rx_end;

            for (uint8_t j = 0; j < 8; j++, line >>= 1) {
                if (!(line & 1))
                    continue;

                int32_t ry = (int32_t)oy + (int32_t)j * size;
                int32_t ry_end = ry + size;

                /*
                 * Crucial for chunked rendering:
                 * preserve any part of the scaled font pixel that
                 * intersects this chunk, even if it starts above it.
                 */
                if (ry_end <= cytl || ry >= cybr)
                    continue;

                int32_t py_start = (ry < cytl) ? cytl : ry;
                int32_t py_end = (ry_end > cybr) ? cybr : ry_end;

                for (int32_t py = py_start; py < py_end; py++) {
                    for (int32_t px = px_start; px < px_end; px++) {
                        set_pixel(
                            (uint16_t)px,
                            (uint16_t)py,
                            r, g, b
                        );
                    }
                }
            }
        }
    }
}

void g2d_internal_set_target(
    uint8_t *dst,
    uint16_t first_y,
    uint16_t rows,
    uint32_t stride_bytes
)
{
    if (dst == NULL ||
        rows == 0 ||
        first_y >= g2d_height ||
        stride_bytes < (uint32_t)g2d_width * G2D_BPP)
    {
        g2d_target = NULL;
        g2d_target_first_y = 0;
        g2d_target_rows = 0;
        g2d_target_stride_bytes = 0;
        return;
    }

    if (rows > (uint16_t)(g2d_height - first_y))
        rows = (uint16_t)(g2d_height - first_y);

    g2d_target = dst;
    g2d_target_first_y = first_y;
    g2d_target_rows = rows;
    g2d_target_stride_bytes = stride_bytes;
}

uint16_t g2d_text_width(char* text, uint8_t size){
  if(!text) return 0;
  uint32_t n=strlen(text);
  const uint32_t w = n * 6 * size;
  return w > 65535? 65535: (uint16_t)w;
}


// ---------------------------------------------------

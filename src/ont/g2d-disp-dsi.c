
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

#include <mathlib.h>

#include <font57.h>

#include <hal/cache_ll.h>
#include <hal/cache_hal.h>

#include <esp_cache.h>
#include <esp_heap_caps_init.h>
#include <esp_heap_caps.h> // esp!!!

#include <onx/log.h>
#include <onx/mem.h>
#include <onx/dsi.h>

#include <g3d.h>
#include <g2d.h>
#include <g2d-disp.h>

// ---------------------------------

#ifdef DO_G3D

#define G2D_STRIDE_BYTES    (G2D_WIDTH * G2D_BPP)
#define G2D_BUF_SIZE        (G2D_WIDTH * G2D_HEIGHT * G2D_BPP)

#define G3D_LINES_PER_CHUNK  24
#define G3D_STRIDE_BYTES    (G3D_WIDTH * G3D_BPP)
#define G3D_BUF_SIZE        (G3D_WIDTH * G3D_LINES_PER_CHUNK * G3D_BPP)

#else

#define G2D_LINES_PER_CHUNK  24
#define G2D_STRIDE_BYTES    (G2D_WIDTH * G2D_BPP)
#define G2D_BUF_SIZE        (G2D_WIDTH * G2D_LINES_PER_CHUNK * G2D_BPP)

#endif

#ifdef G2D_USE_PSRAM
uint8_t* g2d_buf = 0;
#else
DMA_ATTR        uint8_t g2d_buf[G2D_BUF_SIZE] __attribute__((aligned(64)));
#endif
#ifdef DO_G3D
DMA_ATTR static uint8_t g3d_buf[G3D_BUF_SIZE] __attribute__((aligned(64)));
#endif

void g2d_disp_init() {

  dsi_init();

#ifdef G2D_USE_PSRAM
  uint32_t alignment = cache_hal_get_cache_line_size(CACHE_LL_LEVEL_EXT_MEM, CACHE_TYPE_DATA);
  g2d_buf = heap_caps_aligned_calloc(alignment, 1, G2D_BUF_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if(!g2d_buf) log_write("couldn't alloc g2d_buf of %d\n", G2D_BUF_SIZE);
#endif

}

void g2d_disp_loop(){
  dsi_loop();
}

void g2d_disp_render() {

  TIME_BLOCK_START

#ifdef DO_G3D

  g2d_render_rows(g2d_buf, 0, G2D_HEIGHT, G2D_STRIDE_BYTES);

  static float angle = 0.0; angle += 0.01f;

  for (uint16_t y = 0; y < G3D_HEIGHT; y += G3D_LINES_PER_CHUNK) {

      uint16_t rows = G3D_HEIGHT - y;

      if (rows > G3D_LINES_PER_CHUNK)
          rows = G3D_LINES_PER_CHUNK;

      g3d_render_rows(g3d_buf, y, rows, G3D_STRIDE_BYTES, angle);

      dsi_draw_bitmap(g3d_buf, 0, y, G3D_WIDTH, rows, 300 * 128);
  }

#else

  for (uint16_t y = 0; y < G2D_HEIGHT; y += G2D_LINES_PER_CHUNK) {

      uint16_t rows = G2D_HEIGHT - y;

      if (rows > G2D_LINES_PER_CHUNK)
          rows = G2D_LINES_PER_CHUNK;

      g2d_render_rows(g2d_buf, y, rows, G2D_STRIDE_BYTES);

      dsi_draw_bitmap(g2d_buf, 0, y, G2D_WIDTH, rows, 300 * 128);
  }
#endif

  TIME_BLOCK_END("g2d_render", 500*1000)
}

static uint8_t* g2d_target_fb = 0;
static uint16_t g2d_target_first_y = 0;
static uint16_t g2d_target_rows = 0;
static uint32_t g2d_target_stride = 0;

void g2d_disp_set_target(uint8_t* framebuffer, uint16_t first_y, uint16_t rows, uint32_t stride) {

    if (framebuffer == NULL ||
        rows == 0 ||
        first_y >= G2D_HEIGHT ||
        stride < (uint32_t)G2D_WIDTH * G2D_BPP)
    {
        g2d_target_fb = NULL;
        g2d_target_first_y = 0;
        g2d_target_rows = 0;
        g2d_target_stride = 0;
        return;
    }

    if (rows > (uint16_t)(G2D_HEIGHT - first_y))
        rows = (uint16_t)(G2D_HEIGHT - first_y);

    g2d_target_fb = framebuffer;
    g2d_target_first_y = first_y;
    g2d_target_rows = rows;
    g2d_target_stride = stride;
}

static void set_pixel(uint16_t x, uint16_t y, uint16_t colour){

    if (g2d_target_fb == NULL) return;

    if (x >= G2D_WIDTH || y >= G2D_HEIGHT) return;

    if (y < g2d_target_first_y) return;

    if ((uint32_t)y >= (uint32_t)g2d_target_first_y + g2d_target_rows) return;

    const uint32_t local_y = (uint32_t)y - g2d_target_first_y;

    const size_t i = (size_t)local_y * g2d_target_stride + (size_t)x * G2D_BPP;

//  if ((size_t)x * G2D_BPP + 2 >= g2d_target_stride) return; // ??

#if G2D_BPP == 2
    g2d_target_fb[i + 0] = colour & 0xff;
    g2d_target_fb[i + 1] = colour >> 8;
#endif
#if G2D_BPP == 3
    g2d_target_fb[i + 0] = RGB565_TO_B(colour);
    g2d_target_fb[i + 1] = RGB565_TO_G(colour);
    g2d_target_fb[i + 2] = RGB565_TO_R(colour);
#endif
}

// rect up to but not including cxbr / cybr
void g2d_disp_rectangle(uint16_t cxtl, uint16_t cytl,
                        uint16_t cxbr, uint16_t cybr,
                        uint16_t colour){

  for(uint16_t py = cytl; py < cybr; py++){
    for(uint16_t px = cxtl; px < cxbr; px++){
      set_pixel(px,py, colour);
    }
  }
}

void g2d_disp_text(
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
                        set_pixel((uint16_t)px, (uint16_t)py, colour);
                    }
                }
            }
        }
    }
}

uint16_t g2d_disp_text_width(char* text, uint8_t size){
  if(!text) return 0;
  uint32_t n=strlen(text);
  const uint32_t w = n * 6 * size;
  return w > 65535? 65535: (uint16_t)w;
}


// ---------------------------------------------------

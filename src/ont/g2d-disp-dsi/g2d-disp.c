
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

#include <mathlib.h>

#include <font57.h>

#include <esp_attr.h>

#include <hal/cache_ll.h>
#include <hal/cache_hal.h>

#include <esp_cache.h>
#include <esp_heap_caps_init.h>
#include <esp_heap_caps.h> // esp!!!

#include <onx/log.h>
#include <onx/mem.h>

#include <g2d.h>
#include <g2d-disp.h>

#define G2D_BUF_SIZE_PSRAM  (G2D_WIDTH * G2D_HEIGHT          * G2D_BPP_SAMPLED)
#define G2D_BUF_SIZE_SRAM   (G2D_WIDTH * G2D_LINES_PER_CHUNK * G2D_BPP_DIRECT)

;        uint8_t* g2d_buf_psram = 0;
DMA_ATTR uint8_t  g2d_buf_sram[G2D_BUF_SIZE_SRAM ] __attribute__((aligned(64)));

bool g2d_buf_use_sram = true;

// ---------------------------------

void g2d_disp_init() {

  dsi_init();

  uint32_t alignment = cache_hal_get_cache_line_size(CACHE_LL_LEVEL_EXT_MEM, CACHE_TYPE_DATA);

  g2d_buf_psram = heap_caps_aligned_calloc(alignment, 1, G2D_BUF_SIZE_PSRAM,
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

  if(!g2d_buf_psram) log_write("couldn't alloc g2d_buf_psram of %d\n", G2D_BUF_SIZE_PSRAM);
}

void g2d_disp_loop(){
  dsi_loop();
}

void g2d_disp_render(bool g2d_to_display) {

  g2d_buf_use_sram = g2d_to_display;

  if(g2d_to_display){

    for (uint16_t y = 0; y < G2D_HEIGHT; y += G2D_LINES_PER_CHUNK) {

        uint16_t rows = G2D_HEIGHT - y;

        if (rows > G2D_LINES_PER_CHUNK)
            rows = G2D_LINES_PER_CHUNK;

        g2d_render_rows(y, rows, G2D_BPP_DIRECT);

        dsi_draw_bitmap(g2d_buf, 0, y, G2D_WIDTH, rows, 1000);
    }

  } else {

    g2d_render_rows(0, G2D_HEIGHT, G2D_BPP_SAMPLED);
  }
}

void g2d_disp_display(void* buf, uint16_t x, uint16_t y, uint16_t w, uint16_t h){
  dsi_draw_bitmap(buf, x, y, w, h, 1000);
}

inline static void set_pixel(uint16_t first_y, uint16_t rows,
                             uint16_t x, uint16_t y, uint16_t colour,
                             uint8_t bpp, char* g2d_buf_p){

    if(y < first_y) return;
    if(y >= (uint32_t)first_y + rows) return;

    const uint32_t i = ( (y - first_y) * G2D_WIDTH + x ) * bpp;

    switch(bpp){
        case 2: {
            g2d_buf_p[i + 0] = colour & 0xff;
            g2d_buf_p[i + 1] = colour >> 8;
            return;
        }
        case 3: {
            g2d_buf_p[i + 0] = RGB565_TO_B(colour);
            g2d_buf_p[i + 1] = RGB565_TO_G(colour);
            g2d_buf_p[i + 2] = RGB565_TO_R(colour);
            return;
        }
    }
}

// rect up to but not including cxbr / cybr
void g2d_disp_rectangle(uint16_t first_y, uint16_t rows, uint8_t bpp,
                        uint16_t cxtl, uint16_t cytl,
                        uint16_t cxbr, uint16_t cybr,
                        uint16_t colour){

  char* g2d_buf_p = g2d_buf;

  for(uint16_t py = cytl; py < cybr; py++){
    for(uint16_t px = cxtl; px < cxbr; px++){
      set_pixel(first_y,rows, px,py, colour, bpp, g2d_buf_p);
    }
  }
}

void g2d_disp_text(uint16_t first_y, uint16_t rows, uint8_t bpp,
                   int16_t ox, int16_t oy,
                   uint16_t cxtl, uint16_t cytl,
                   uint16_t cxbr, uint16_t cybr,
                   char *text,
                   uint16_t colour, uint8_t size) {

    if (text == NULL || size == 0) return;

    char* g2d_buf_p = g2d_buf;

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
                        set_pixel(first_y,rows, (uint16_t)px, (uint16_t)py, colour, bpp, g2d_buf_p);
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

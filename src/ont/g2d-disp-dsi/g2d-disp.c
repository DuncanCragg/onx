
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

#include <mathlib.h>

#include <font57.h>

#include <esp_attr.h>

#include <onx/log.h>
#include <onx/mem.h>

#include <g2d.h>
#include <g2d-disp.h>

// G2D_BUF_SIZE_SRAM must be multiple of 64, which is true while G2D_WIDTH = 640!
#define G2D_BUF_SIZE_SRAM   (G2D_WIDTH * G2D_LINES_PER_CHUNK * G2D_BPP_DIRECT)
#define G2D_BUF_SIZE_PSRAM  (G2D_WIDTH * G2D_HEIGHT          * G2D_BPP_SAMPLED)

DMA_ATTR uint8_t  g2d_buf_sram[G2D_BUF_SIZE_SRAM ] __attribute__((aligned(64)));
;        uint8_t* g2d_buf_psram = 0;

bool g2d_buf_use_sram = true;

// ---------------------------------

void g2d_disp_init(){

  dsi_init();

  g2d_buf_psram = mem_alloc_psram(G2D_BUF_SIZE_PSRAM);

  if(!g2d_buf_psram) log_write("couldn't alloc g2d_buf_psram of %d\n", G2D_BUF_SIZE_PSRAM);
}

void g2d_disp_loop(){
  dsi_loop();
}

void g2d_disp_render(bool g2d_to_display){

  g2d_buf_use_sram = g2d_to_display;

  if(g2d_to_display){

    for(uint16_t y = 0; y < G2D_HEIGHT; y += G2D_LINES_PER_CHUNK){

        uint16_t rows = G2D_HEIGHT - y;

        if(rows > G2D_LINES_PER_CHUNK)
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

uint16_t g2d_disp_text_width(char* text, uint8_t size){
  if(!text) return 0;
  uint32_t n=strlen(text);
  const uint32_t w = n * 6 * size;
  return w > 65535? 65535: (uint16_t)w;
}


// ---------------------------------------------------

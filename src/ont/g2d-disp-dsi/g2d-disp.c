
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

#include <lib/maths.h>

#include <font57.h>

#include <esp_attr.h>

#include <onx/log.h>
#include <onx/mem.h>

#include <g2d.h>
#include <g2d-disp.h>

// G2D_BUF_SIZE_STRIPS must be multiple of 64, which is true while G2D_WIDTH = 640!
#define G2D_BUF_SIZE_STRIPS  (G2D_WIDTH * G2D_LINES_PER_CHUNK * G2D_BPP_DIRECT)
#define G2D_BUF_SIZE_FULLSC  (G2D_WIDTH * G2D_HEIGHT          * G2D_BPP_SAMPLED)

DMA_ATTR uint8_t g2d_buf_strips_0[G2D_BUF_SIZE_STRIPS] __attribute__((aligned(64)));
DMA_ATTR uint8_t g2d_buf_strips_1[G2D_BUF_SIZE_STRIPS] __attribute__((aligned(64)));
bool             g2d_buf_draw = 0;
uint8_t*         g2d_buf_fullsc = 0;
bool             g2d_buf_use_strips = true;

// ---------------------------------

void g2d_disp_init(){

  dsi_init();

  g2d_buf_fullsc = mem_alloc_psram(G2D_BUF_SIZE_FULLSC);

  if(!g2d_buf_fullsc) log_write("couldn't alloc g2d_buf_fullsc of %d\n", G2D_BUF_SIZE_FULLSC);
}

void g2d_disp_loop(){
  dsi_loop();
}

void g2d_disp_render(bool g2d_to_display){

  g2d_buf_use_strips = g2d_to_display;

  if(g2d_to_display){

    for(uint16_t y = 0; y < G2D_HEIGHT; y += G2D_LINES_PER_CHUNK){

        uint16_t h = G2D_HEIGHT - y;

        if(h > G2D_LINES_PER_CHUNK) h = G2D_LINES_PER_CHUNK;

        g2d_render_rows(y, h, G2D_BPP_DIRECT);

        dsi_draw_strip(g2d_buf, y, h);

        g2d_buf_draw = !g2d_buf_draw;
    }

  } else {

    g2d_render_rows(0, G2D_HEIGHT, G2D_BPP_SAMPLED);

  }
}

void g2d_disp_display(void* buf, uint16_t y, uint16_t h){

  dsi_draw_strip(buf, y, h);
}

// ---------------------------------------------------


// drawing into huge buffer, plus basic fonts, based on code from ATC1441

#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

#include <boards.h>

#include <lib/maths.h>

#include <font57.h>

#include <onx/log.h>
#include <onx/mem.h>

#include <g2d.h>
#include <g2d-disp.h>

#define G2D_BUF_SIZE_STRIPS (G2D_WIDTH * G2D_LINES_PER_CHUNK * G2D_BPP_DIRECT)
#define G2D_BUF_SIZE_FULLSC (G2D_WIDTH * G2D_HEIGHT          * G2D_BPP_SAMPLED)

uint8_t  g2d_buf_strips[G2D_BUF_SIZE_STRIPS] __attribute__((aligned(64)));
bool     g2d_buf_draw = 0; // not used for double buffering (yet!)
uint8_t  g2d_buf_fullsc_x[G2D_BUF_SIZE_FULLSC] __attribute__((aligned(64)));
uint8_t* g2d_buf_fullsc = 0;

// ---------------------------------

void g2d_disp_init(){

  display_init();

  g2d_buf_fullsc = g2d_buf_fullsc_x;
}

void g2d_disp_loop(){
}

void g2d_disp_render(bool g2d_to_display){

  g2d_render_rows(0, G2D_HEIGHT, G2D_BPP_DIRECT);

  if(g2d_to_display){

    display_write_out_buffer(g2d_buf, (G2D_WIDTH * G2D_HEIGHT * G2D_BPP_DIRECT));
  }
}

void g2d_disp_display(void* buf, uint16_t y, uint16_t h){

  display_write_out_buffer(buf, (G2D_WIDTH * h * G2D_BPP_DIRECT));
}

// ---------------------------------------------------

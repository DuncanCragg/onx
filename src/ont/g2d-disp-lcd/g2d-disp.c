
// drawing into huge buffer, plus basic fonts, based on code from ATC1441

#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

#include <boards.h>

#include <mathlib.h>

#include <font57.h>

#include <g2d.h>
#include <g2d-disp.h>

#define G2D_BUF_SIZE_SRAM   (G2D_WIDTH * G2D_HEIGHT * G2D_BPP_DIRECT)

uint8_t  g2d_buf_sram[G2D_BUF_SIZE_SRAM + 4] __attribute__((aligned(64)));
uint8_t* g2d_buf_psram = 0; // not used

bool g2d_buf_use_sram = true;

// ---------------------------------

void g2d_disp_init(){

  display_init();
}

void g2d_disp_loop(){
}

void g2d_disp_render(bool g2d_to_display){

  g2d_buf_use_sram = true;

  g2d_render_rows(0, G2D_HEIGHT, G2D_BPP_DIRECT);

  if(g2d_to_display) display_write_out_buffer(g2d_buf, (G2D_WIDTH * G2D_HEIGHT * G2D_BPP_DIRECT));
}

void g2d_disp_display(void* buf, uint16_t x, uint16_t y, uint16_t w, uint16_t h){
  display_write_out_buffer(buf, w * h * G2D_BPP_DIRECT);
}


uint16_t g2d_disp_text_width(char* text, uint8_t size){
  if(!text) return 0;
  uint32_t n=strlen(text);
  const uint32_t w = n * 6 * size;
  return w > 65535? 65535: (uint16_t)w;
}

// ---------------------------------------------------

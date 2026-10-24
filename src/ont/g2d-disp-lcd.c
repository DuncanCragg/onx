
// drawing into huge buffer, plus basic fonts, based on code from ATC1441

#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

#include <boards.h>

#include <onx/display.h>

#include <mathlib.h>
#include <g2d.h>
#include <g2d-disp.h>

#include <font57.h>

// ---------------------------------
// XXX using ST7789_* here! define SCREEN_WIDTH in board file

uint16_t g2d_width =ST7789_WIDTH;
uint16_t g2d_height=ST7789_HEIGHT;
uint8_t  g2d_bpp = 2;

#define LCD_BUFFER_STRIDE  (ST7789_WIDTH * 2)
#define LCD_BUFFER_SIZE    (ST7789_WIDTH * 2 * ST7789_HEIGHT)
uint8_t g2d_buf[LCD_BUFFER_SIZE + 4];

// ---------------------------------

void g2d_disp_init() {

  display_init();
}

void g2d_disp_loop(){
}

void g2d_disp_render() {

  g2d_render_rows(g2d_buf, 0, g2d_height, LCD_BUFFER_STRIDE);

  display_write_out_buffer(g2d_buf, LCD_BUFFER_SIZE);
}

void g2d_disp_set_target(uint8_t* framebuffer, uint16_t first_y, uint16_t rows, uint32_t stride){
}

static void set_pixel(uint16_t x, uint16_t y, uint16_t colour) {
  uint32_t i = 2 * (x + (y * ST7789_WIDTH));
  g2d_buf[i]   = colour >> 8;
  g2d_buf[i+1] = colour & 0xff;
}

void g2d_disp_rectangle(uint16_t cxtl, uint16_t cytl,
                        uint16_t cxbr, uint16_t cybr,
                        uint16_t colour){

  for(uint16_t py = cytl; py < cybr; py++){
    for(uint16_t px = cxtl; px < cxbr; px++){
      set_pixel(px, py, colour);
    }
  }
}

void g2d_disp_text(int16_t ox, int16_t oy,
                   uint16_t cxtl, uint16_t cytl,
                   uint16_t cxbr, uint16_t cybr,
                   char* text,
                   uint16_t colour, uint8_t size){

  for(uint16_t p = 0; p < strlen(text); p++){

    int16_t xx = ox + (p * 6 * size);

    unsigned char c=text[p];

    if(c < 32 || c >= 127) c=' ';

    for(uint8_t i = 0; i < 6; i++) {

      uint8_t line = i<5? font57[c * 5 + i]: 0;

      int16_t rx=xx + i * size;

    ; if(rx<cxtl || rx>=cxbr) continue;

      for(uint8_t j = 0; j < 8; j++, line >>= 1){

        int16_t ry=oy + j * size;

      ; if(ry<cytl || ry>=cybr) continue;

      ; if(!(line & 1)) continue;

        uint16_t col=colour;
        uint16_t yh=ry+size;
        uint16_t xw=rx+size;

        if(yh > cybr) yh=cybr;
        if(xw > cxbr) xw=cxbr;

        for(uint16_t py = ry; py < yh; py++){
          for(uint16_t px = rx; px < xw; px++){
            set_pixel(px, py, col);
          }
        }
      }
    }
  }
}

uint16_t g2d_disp_text_width(char* text, uint8_t size){
  if(!text) return 0;
  uint16_t n=strlen(text);
  const uint32_t w = n * 6 * size;
  return w > 65535? 65535: (uint16_t)w;
}

// ---------------------------------------------------

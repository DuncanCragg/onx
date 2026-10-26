
// drawing into huge buffer, plus basic fonts, based on code from ATC1441

#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

#include <boards.h>

#include <onx/display.h>

#include <mathlib.h>

#include <g3d.h>
#include <g2d.h>
#include <g2d-disp.h>

#include <font57.h>

// ---------------------------------
// G2D_WIDTH =ST7789_WIDTH    ??
// G2D_HEIGHT=ST7789_HEIGHT

#define G2D_BUF_SIZE        (G2D_WIDTH * G2D_HEIGHT * G2D_BPP)
uint8_t g2d_buf[G2D_BUF_SIZE + 4];

#ifdef DO_G3D

#define G3D_LINES_PER_CHUNK 35
#define G3D_BUF_SIZE        (G3D_WIDTH * G3D_LINES_PER_CHUNK * G3D_BPP)

uint8_t g3d_buf[G3D_BUF_SIZE];

#endif

// ---------------------------------

void g2d_disp_init() {

  display_init();
}

void g2d_disp_loop(){
}

void g2d_disp_render() {

  g2d_render_rows(0, G2D_HEIGHT);

#ifndef DO_G3D

  display_write_out_buffer(g2d_buf, G2D_BUF_SIZE);

#else

  static float angle = 0.0; angle += 0.01f;
  g3d_begin_frame(angle);

  for (uint16_t y = 0; y < G3D_HEIGHT; y += G3D_LINES_PER_CHUNK) {

      uint16_t rows = G3D_HEIGHT - y;

      if (rows > G3D_LINES_PER_CHUNK)
          rows = G3D_LINES_PER_CHUNK;

      g3d_render_rows(y, rows);

      display_write_out_buffer(g3d_buf, G3D_BUF_SIZE);
  }
#endif
}

static void set_pixel(uint16_t x, uint16_t y, uint16_t colour) {
  uint32_t i = 2 * (x + (y * G2D_WIDTH));
  g2d_buf[i]   = colour >> 8;
  g2d_buf[i+1] = colour & 0xff;
}

void g2d_disp_rectangle(uint16_t first_y, uint16_t rows,
                        uint16_t cxtl, uint16_t cytl,
                        uint16_t cxbr, uint16_t cybr,
                        uint16_t colour){

  for(uint16_t py = cytl; py < cybr; py++){
    for(uint16_t px = cxtl; px < cxbr; px++){
      set_pixel(px, py, colour);
    }
  }
}

void g2d_disp_text(uint16_t first_y, uint16_t rows,
                   int16_t ox, int16_t oy,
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

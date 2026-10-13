
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

#include <mathlib.h>
#include <g2d.h>
#include <g2d-internal.h>

#include <font57.h>

#include <esp_heap_caps.h> // esp!!!

#include <onx/log.h>
#include <onx/mem.h>
#include <onx/dsi.h>

#define CACHE_LINE_ALIGN_BY 64

// ---------------------------------

extern uint16_t screen_width;  // 1280
extern uint16_t screen_height; //  800

#define FULL_WH    640
#define FULL_HW    131

#define G2D_DUPES    3

uint16_t g2d_width = FULL_WH;
uint16_t g2d_height= FULL_HW;

#define LINES_PER_CHUNK 16
#define NUM_CHUNKS  (FULL_HW / LINES_PER_CHUNK)

#define BPP 3
#define BUFFER_SIZE (FULL_HW * FULL_WH * BPP)

DMA_ATTR static uint8_t g2d_buf[247 * 1024] __attribute__((aligned(CACHE_LINE_ALIGN_BY)));

void g2d_init() {
  // call dsi init from here! REVISIT
}

void g2d_clear_screen() {
  memset(g2d_buf, 0x00, BUFFER_SIZE);
}

void g2d_render() {
  TIME_BLOCK_START
  uint16_t chch=0;
  for(uint16_t g2d_dupes=0; g2d_dupes < G2D_DUPES; g2d_dupes++){
    for(uint16_t ch=0; ch<NUM_CHUNKS; ch++, chch++){
      uint32_t off = FULL_WH * BPP * LINES_PER_CHUNK * ch;
      dsi_draw_bitmap(g2d_buf + off, 0, LINES_PER_CHUNK * chch, FULL_WH, LINES_PER_CHUNK, 300 * 128);
    }
  }
  TIME_BLOCK_END("g2d_render")
}

static void set_pixel(uint16_t x, uint16_t y, uint8_t r, uint8_t g, uint8_t b){

  uint32_t i = (x + (y * FULL_WH)) * BPP;

  if(i + 2 >= BUFFER_SIZE) return;

  g2d_buf[i + 0] = b;
  g2d_buf[i + 1] = g;
  g2d_buf[i + 2] = r;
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

void g2d_internal_text(int16_t ox, int16_t oy,
                       uint16_t cxtl, uint16_t cytl,
                       uint16_t cxbr, uint16_t cybr,
                       char* text,
                       uint16_t colour, uint8_t size){

  uint8_t r = RGB565_TO_R(colour);
  uint8_t g = RGB565_TO_G(colour);
  uint8_t b = RGB565_TO_B(colour);

  for(uint16_t p = 0; p < strlen(text); p++){      // each char/glyph

    int16_t xx = ox + (p * 6 * size);

    unsigned char c=text[p];

    if(c < 32 || c >= 127) c=' ';

    for(uint8_t i = 0; i < 6; i++) {               // each vert line of char

      uint8_t line = i<5? font57[c * 5 + i]: 0;

      int16_t rx=xx + i * size;

    ; if(rx<cxtl || rx>=cxbr) continue;

      for(uint8_t j = 0; j < 8; j++, line >>= 1){  // each pixel in line

        int16_t ry=oy + j * size;

      ; if(ry<cytl || ry>=cybr) continue;

      ; if(!(line & 1)) continue;

        uint16_t yh=ry+size;
        uint16_t xw=rx+size;

        if(yh > cybr) yh=cybr;
        if(xw > cxbr) xw=cxbr;

        for(uint16_t py = ry; py < yh; py++){
          for(uint16_t px = rx; px < xw; px++){
            set_pixel(px, py, r,g,b);
          }
        }
      }
    }
  }
}

uint16_t g2d_text_width(char* text, uint8_t size){
  if(!text) return 0;
  uint16_t n=strlen(text);
  return n * 6 * size;
}

// ---------------------------------------------------

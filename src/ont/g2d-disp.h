#ifndef G2D_DISP_H
#define G2D_DISP_H

#include <g2d-disp-props.h>

void g2d_disp_init();
void g2d_disp_loop();

void g2d_disp_rectangle(uint16_t first_y, uint16_t rows, uint8_t bpp,
                        uint16_t cxtl, uint16_t cytl,
                        uint16_t cxbr, uint16_t cybr,
                        uint16_t colour);

void g2d_disp_text(uint16_t first_y, uint16_t rows, uint8_t bpp,
                   int16_t ox, int16_t oy,
                   uint16_t cxtl, uint16_t cytl,
                   uint16_t cxbr, uint16_t cybr,
                   char* text,
                   uint16_t colour, uint8_t size);

void g2d_disp_render(bool g2d_to_display);
void g2d_disp_display(void* buf, uint16_t x, uint16_t y, uint16_t w, uint16_t h);

uint16_t g2d_disp_text_width(char* text, uint8_t size);

#endif

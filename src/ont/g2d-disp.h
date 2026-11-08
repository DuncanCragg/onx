#ifndef G2D_DISP_H
#define G2D_DISP_H

void g2d_disp_init();
void g2d_disp_loop();
void g2d_disp_render(bool g2d_to_display);
void g2d_disp_display(void* buf, uint16_t x, uint16_t y, uint16_t w, uint16_t h);

uint16_t g2d_disp_text_width(char* text, uint8_t size);

#endif

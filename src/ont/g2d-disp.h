#ifndef G2D_DISP_H
#define G2D_DISP_H

extern uint16_t g2d_width;
extern uint16_t g2d_height;
extern uint8_t  g2d_bpp;

#ifdef ESP_PLATFORM // REVISIT
#define G2D_USE_PSRAM
#endif

#ifdef G2D_USE_PSRAM
extern uint8_t* g2d_buf;
#else
extern uint8_t g2d_buf[];
#endif

void g2d_disp_init();
void g2d_disp_loop();

void g2d_disp_set_target(uint8_t* framebuffer, uint16_t first_y, uint16_t rows, uint32_t stride);

void g2d_disp_rectangle(uint16_t cxtl, uint16_t cytl,
                        uint16_t cxbr, uint16_t cybr,
                        uint16_t colour);

void g2d_disp_text(int16_t ox, int16_t oy,
                   uint16_t cxtl, uint16_t cytl,
                   uint16_t cxbr, uint16_t cybr,
                   char* text,
                   uint16_t colour, uint8_t size);

void g2d_disp_render();

uint16_t g2d_disp_text_width(char* text, uint8_t size);

#endif


#include <onx/display.h>

#define G2D_WIDTH   240
#define G2D_HEIGHT  280

#define G2D_ASPECT 0.86f

#define G2D_BPP_DIRECT  2
#define G2D_BPP_SAMPLED 2

#define G2D_DISP_BIG_END 1
#define G2D_DISP_BGR     0

#define G2D_LINES_PER_CHUNK  35

inline void g2d_disp_set_pixel(uint16_t first_y, uint16_t rows,
                               uint16_t x, uint16_t y, uint16_t colour,
                               uint8_t bpp, char* g2d_buf_p){

  uint32_t i = ((y * G2D_WIDTH) + x) * G2D_BPP_DIRECT;
  g2d_buf_p[i+0] = colour >> 8;
  g2d_buf_p[i+1] = colour & 0xff;
}



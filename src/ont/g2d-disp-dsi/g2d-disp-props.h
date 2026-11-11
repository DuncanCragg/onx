
#include <onx/dsi.h>

#define G2D_WIDTH   (SCREEN_WIDTH/2)
#define G2D_HEIGHT  (SCREEN_HEIGHT/2)

#define G2D_ASPECT 1.78f

#define G2D_BPP_DIRECT  3
#define G2D_BPP_SAMPLED 2

#define G2D_DISP_BIG_END 0
#define G2D_DISP_BGR     1

#define G2D_LINES_PER_CHUNK  24

inline void g2d_disp_set_pixel(uint16_t first_y, uint16_t rows,
                               uint16_t x, uint16_t y, uint16_t colour,
                               uint8_t bpp, char* g2d_buf_p){

    if(y < first_y) return;
    if(y >= (uint32_t)first_y + rows) return;

    const uint32_t i = ( (y - first_y) * G2D_WIDTH + x ) * bpp;

    switch(bpp){
        case 2: {
            g2d_buf_p[i + 0] = colour & 0xff;
            g2d_buf_p[i + 1] = colour >> 8;
            return;
        }
        case 3: {
            g2d_buf_p[i + 0] = RGB565_TO_B(colour);
            g2d_buf_p[i + 1] = RGB565_TO_G(colour);
            g2d_buf_p[i + 2] = RGB565_TO_R(colour);
            return;
        }
    }
}




#include <onx/dsi.h>

#define G2D_WIDTH   (SCREEN_WIDTH/2)
#define G2D_HEIGHT  (SCREEN_HEIGHT/2)

#define G2D_BPP_DIRECT  3
#define G2D_BPP_SAMPLED 2

#define G2D_DISP_BIG_END 0
#define G2D_DISP_BGR     1

#define G2D_LINES_PER_CHUNK  24

// ----

extern uint8_t  g2d_buf_strips_0[];
extern uint8_t  g2d_buf_strips_1[];
extern bool     g2d_buf_draw;
extern uint8_t* g2d_buf_fullsc;
extern bool     g2d_buf_use_strips;

#define g2d_buf_strips (g2d_buf_draw?       g2d_buf_strips_1: g2d_buf_strips_0)
#define g2d_buf        (g2d_buf_use_strips? g2d_buf_strips: g2d_buf_fullsc)



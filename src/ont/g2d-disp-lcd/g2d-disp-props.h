
#include <onx/display.h>

#define G2D_WIDTH   SCREEN_WIDTH
#define G2D_HEIGHT  SCREEN_HEIGHT

#define G2D_BPP_DIRECT  2
#define G2D_BPP_SAMPLED 2

#define G2D_DISP_BIG_END 1
#define G2D_DISP_BGR     0

#define G2D_LINES_PER_CHUNK  35
#define G2D_DISP_LCD_NO_FULLSCREEN // G2D_DISP_LCD_FULLSCREEN

// ----

extern uint8_t  g2d_buf_strips[];
extern bool     g2d_buf_draw; // not used for double buffering (yet!)
extern uint8_t* g2d_buf_fullsc;

#ifdef G2D_DISP_LCD_FULLSCREEN
#define g2d_buf g2d_buf_fullsc
#else
#define g2d_buf g2d_buf_strips
#endif



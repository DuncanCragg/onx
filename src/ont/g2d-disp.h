#ifndef G2D_DISP_H
#define G2D_DISP_H

// G2D_BUF_SIZE_STRIPS must be multiple of 64, which is true while G2D_WIDTH = 640!
#define G2D_BUF_SIZE_STRIPS (G2D_WIDTH * G2D_LINES_PER_CHUNK * G2D_BPP_DIRECT)
#define G2D_BUF_SIZE_FULLSC (G2D_WIDTH * G2D_HEIGHT          * G2D_BPP_SAMPLED)

void g2d_disp_init();
void g2d_disp_loop();
void g2d_disp_render(bool g2d_to_display);
void g2d_disp_display(void* buf, uint16_t y, uint16_t h);

#endif

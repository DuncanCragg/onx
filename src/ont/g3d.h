#ifndef __G3D_H__
#define __G3D_H__

extern uint16_t g3d_width;
extern uint16_t g3d_height;

void g3d_draw_frame(uint8_t *framebuffer, int stride, float angle);
void g3d_draw_frame_rows(uint8_t *framebuffer, int stride, float angle, uint16_t first_y, uint16_t rows);

#endif

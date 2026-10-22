#ifndef __G3D_H__
#define __G3D_H__

extern uint16_t g3d_width;
extern uint16_t g3d_height;

void g3d_render_rows(uint8_t* framebuffer, uint16_t first_y, uint16_t rows, uint32_t stride, float angle);

#endif

#ifndef __G3D_H__
#define __G3D_H__

void g3d_begin_frame(float angle);
void g3d_render_rows(uint16_t first_y, uint16_t rows);
void g3d_render(bool g2d_to_display);

#endif

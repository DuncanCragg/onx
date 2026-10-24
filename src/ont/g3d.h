#ifndef __G3D_H__
#define __G3D_H__

#define G3D_RGB888
#ifdef G3D_RGB888
#define G3D_BPP 3
#else
#define G3D_BPP 2
#endif

#define G3D_WIDTH   640
#define G3D_HEIGHT  360

void g3d_render_rows(uint8_t* framebuffer, uint16_t first_y, uint16_t rows, uint32_t stride, float angle);

#endif

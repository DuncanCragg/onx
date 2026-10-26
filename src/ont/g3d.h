#ifndef __G3D_H__
#define __G3D_H__

#define G3D_BPP 3

#if G3D_BPP == 3
#define G3D_RGB888
#endif

#define G3D_WIDTH   640
#define G3D_HEIGHT  360
#define G3D_STRIDE_BYTES (G3D_WIDTH * G3D_BPP)

extern uint8_t g3d_buf[];

void g3d_begin_frame(float angle);
void g3d_render_rows(uint16_t first_y, uint16_t rows);

#endif

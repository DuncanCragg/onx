#ifndef __G3D_H__
#define __G3D_H__

#ifdef ESP_PLATFORM

#define G3D_BPP       3
#define G3D_WIDTH   640
#define G3D_HEIGHT  360

#else

#define G3D_BPP       2
#define G3D_WIDTH   240
#define G3D_HEIGHT  280

#endif

#define G3D_STRIDE_BYTES (G3D_WIDTH * G3D_BPP)

#if G3D_BPP == 3
#define G3D_RGB888
#endif

extern uint8_t g3d_buf[];

void g3d_begin_frame(float angle);
void g3d_render_rows(uint16_t first_y, uint16_t rows);

#endif

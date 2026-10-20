#ifndef G2D_INTERNAL_H
#define G2D_INTERNAL_H

void g2d_internal_rectangle(uint16_t cxtl, uint16_t cytl,
                            uint16_t cxbr, uint16_t cybr,
                            uint16_t colour);

void g2d_internal_text(int16_t ox, int16_t oy,
                       uint16_t cxtl, uint16_t cytl,
                       uint16_t cxbr, uint16_t cybr,
                       char* text,
                       uint16_t colour, uint8_t size);

void g2d_internal_render();

void g2d_internal_set_target(
  uint8_t *dst,
  uint16_t first_y,
  uint16_t rows,
  uint32_t stride_bytes
);

#endif

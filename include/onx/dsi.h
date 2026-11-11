#ifndef __DSI__H
#define __DSI__H

#include <dsi-props.h>

void     dsi_init();
void     dsi_loop();
void     dsi_draw_bitmap(void* buf, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint32_t wait_for_us);
void     dsi_draw_strip(void* buf, uint16_t y, uint16_t h);
void     dsi_set_rotation(uint16_t r);
uint8_t* dsi_get_fb(uint8_t i);

#endif




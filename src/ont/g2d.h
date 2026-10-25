#ifndef __G2D_H__
#define __G2D_H__

#include <stdint.h>
#include <stdbool.h>

#ifdef ESP_PLATFORM // REVISIT

#define DO_G3D
#define G2D_USE_PSRAM

#endif // ESP_PLATFORM

// ----

#ifdef DO_G3D

#define G2D_BPP 2

#ifdef G2D_USE_PSRAM
#define G2D_LARGE
#endif

#else // DO_G3D

#ifdef ESP_PLATFORM // REVISIT

#define G2D_BPP 3
#define G2D_LARGE

#else // ESP_PLATFORM

#define G2D_BPP 2

#endif // ESP_PLATFORM

#endif // DO_G3D

// ----

#ifdef G2D_LARGE

#define G2D_WIDTH   640
#define G2D_HEIGHT  360

#else

#define G2D_WIDTH   240
#define G2D_HEIGHT  280

#endif

#ifdef G2D_USE_PSRAM
extern uint8_t* g2d_buf;
#else
extern uint8_t g2d_buf[];
#endif

#define RGB565_TO_R(c) ((uint8_t)(((c) & 0xf800) >>  8))
#define RGB565_TO_G(c) ((uint8_t)(((c) & 0x07e0) >>  3))
#define RGB565_TO_B(c) ((uint8_t)(((c) & 0x001f) <<  3))

#define G2D_WHITE    0xffff
#define G2D_BLACK    0x0000
#define G2D_GREY_1E  0xf79e // 1.1.1.1:0/1.1.1:1.0.0/1:1.1.1.0
#define G2D_GREY_1D  0xef5d // 1.1.1.0:1/1.1.1:0.1.0/1:1.1.0.1
#define G2D_GREY_1C  0xe71c // 1.1.1.0:0/1.1.1:0.0.0/1:1.1.0.0
#define G2D_GREY_1B  0xdedb // 1.1.0.1:1/1.1.0:1.1.0/1:1.0.1.1
#define G2D_GREY_1A  0xd69a // 1.1.0.1:0/1.1.0:1.0.0/1:1.0.1.0
#define G2D_GREY_F   0x7bef // 0.1.1.1:1/0.1.1:1.1.1/0:1.1.1.1
#define G2D_GREY_7   0x39e7 // 0.0.1.1:1/0.0.1:1.1.1/0:0.1.1.1
#define G2D_GREY_3   0x18e3 // 0.0.0.1:1/0.0.0:1.1.1/0:0.0.1.1
#define G2D_GREY_1   0x0861 // 0.0.0.0:1/0.0.0:0.1.1/0:0.0.0.1
#define G2D_RED      0xf800 // 1.1.1.1:1/0.0.0:0.0.0/0:0.0.0.0
#define G2D_GREEN    0x07e0 // 0.0.0.0:0/1.1.1:1.1.1/0:0.0.0.0
#define G2D_GREEN_18 0x0600 // 0.0.0.0:0/1.1.0:0.0.0/0:0.0.0.0
#define G2D_BLUE     0x001f // 0.0.0.0:0/0.0.0:0.0.0/1:1.1.1.1
#define G2D_YELLOW   0xffe0 // 1.1.1.1:1/1.1.1:1.1.1/0:0.0.0.0
#define G2D_ORANGE   0xf4c0 // 1.1.1.1:0/1.0.0:1.1.0/0:0.0.0.0
#define G2D_YELLOW_F 0x7be0 // 0.1.1.1:1/0.1.1:1.1.1/0:0.0.0.0
#define G2D_MAGENTA  0xf81f // 1.1.1.1:1/0.0.0:0.0.0/1:1.1.1.1
#define G2D_CYAN     0x07ff // 0.0.0.0:0/1.1.1:1.1.1/1:1.1.1.1

#define G2D_RGB256(r,g,b) ((((uint16_t)(r)&0xf8)<<8)|(((uint16_t)(g)&0xfc)<<3)|((uint16_t)(b)>>3))
#define G2D_8_TO_16(h,l)  ((((uint16_t)(h))<<8)|((uint16_t)(l)))

void g2d_init();
void g2d_loop();

void g2d_render();

typedef void (*g2d_node_ev)(bool down,
                            int16_t dx, int16_t dy,
                            uint16_t cb_control, uint16_t cb_data);

/*
 Create node at (x,y) size (w,h) with cb(id, args).
 Returns id (which increments from 1)
 Max # nodes: 255
 Caller must check return id=0 which means either
 no more nodes free or the node would be invisible
 If parent_id==0 then it's the root node and the
 whole previous tree is discarded so can be rebuilt.
 .. so beware of using a 0 return id as the next parent!
*/
uint8_t g2d_node_create(uint8_t  parent_id,
                        int16_t x, int16_t y,
                        uint16_t w, uint16_t h,
                        g2d_node_ev cb,
                        uint16_t cb_control, uint16_t cb_data);

void g2d_node_rectangle(uint8_t node_id, int16_t x, int16_t y,
                        uint16_t w, uint16_t h, uint16_t colour);

void g2d_node_text(uint8_t node_id, int16_t x, int16_t y,
                   uint16_t colour, uint8_t size, char* fmt, ...);

/*
 Render a vertical slice of the screen.

 first_y:      Y coordinate of the first screen row represented by framebuffer
 rows:         number of rows to render
 stride:       number of bytes between successive buffer rows
 framebuffer:  reusable buffer supplied by the caller
*/
void g2d_render_rows(uint8_t* framebuffer, uint16_t first_y, uint16_t rows, uint32_t stride);

bool g2d_scene_sample(uint16_t x, uint16_t y, uint8_t* r, uint8_t* g, uint8_t* b);

const uint8_t* g2d_rowcache_get(uint16_t y);

uint16_t g2d_text_width(char* text, uint8_t size);

uint16_t g2d_node_width(uint8_t node_id);
uint16_t g2d_node_height(uint8_t node_id);

/*
 Fire callback for touch events in deepest/newest bounding box.
 Set "down" true while touched plus one more set to false for up
 Do this in the interrupt context and handle the events quickly.
*/
void g2d_touch_event(bool down, uint16_t tx, uint16_t ty);

/*
 Flag that the above g2d_touch_event() handler has been called and there's work to do.
 Resets once it returns true.
*/
bool g2d_pending();

#endif

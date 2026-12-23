#ifndef __G2D_H__
#define __G2D_H__

#include <stdint.h>
#include <stdbool.h>

// --------------------------------------------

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
#define G2D_LEMON    0xff88 // 1.1.1.1:1/1.1.1:1.0.0/0:1.0.0.0
#define G2D_ORANGE   0xf4c0 // 1.1.1.1:0/1.0.0:1.1.0/0:0.0.0.0
#define G2D_MAGENTA  0xf81f // 1.1.1.1:1/0.0.0:0.0.0/1:1.1.1.1
#define G2D_CYAN     0x07ff // 0.0.0.0:0/1.1.1:1.1.1/1:1.1.1.1

#define G2D_DEFAULT_CORNER_RADIUS 6

#define G2D_RGB256(r,g,b) ((((uint16_t)(r)&0xf8)<<8)|(((uint16_t)(g)&0xfc)<<3)|((uint16_t)(b)>>3))
#define G2D_8_TO_16(h,l)  ((((uint16_t)(h))<<8)|((uint16_t)(l)))

void g2d_init();
void g2d_loop();

void g2d_render(bool g2d_to_display);
void g2d_display(void* buf, uint16_t y, uint16_t h);

typedef void (*g2d_node_ev)(bool down,
                            int16_t dx, int16_t dy,
                            uint16_t cb_control, uint16_t cb_data);

/*
 * Starts a new scene, discarding the last one, and returns its root node (a
 * container covering the screen). Everything is then created under that.
 */
uint16_t g2d_scene_begin(void);

/*
 * Create node at (x,y) size (w,h) with cb(id, args).
 * Returns id (which increments from 1)
 * Max # nodes: 65535
 * Caller must check return id=0 which means either
 * no more nodes free or the node would be invisible.
 * Needs a real parent: with 0, "no node" (e.g. from a failed
 * create), it returns 0.
 */
uint16_t g2d_node_create(uint16_t  parent_id,
                         int16_t x, int16_t y,
                         uint16_t w, uint16_t h,
                         g2d_node_ev cb,
                         uint16_t cb_control, uint16_t cb_data);

void g2d_node_rectangle(uint16_t node_id, int16_t x, int16_t y,
                        uint16_t w, uint16_t h, uint16_t colour,
                        uint8_t corner_radius);

void g2d_node_text(uint16_t node_id, int16_t x, int16_t y,
                   uint16_t colour, uint8_t size, char* fmt, ...);

void g2d_render_rows(uint16_t first_y, uint16_t rows, uint8_t bpp);

const uint8_t* g2d_scene_sample(uint16_t x, uint16_t y);

const uint8_t* g2d_rowcache_get(uint16_t y);

uint16_t g2d_text_width(char* text, uint8_t size);

uint16_t g2d_node_width(uint16_t node_id);
uint16_t g2d_node_height(uint16_t node_id);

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
bool g2d_pending(void);        // touch events are queued, waiting for g2d_touch_process()

bool g2d_touch_process(void);  // run the queued events through their node callbacks
void g2d_touch_flush(void);    // throw away any queued, unprocessed events
void g2d_touch_cancel(void);   // ...and forget which node has the current touch

/* g2d-disp-props.h is display-dependent properties and inline functions. It depends on the
   above, plus all g2d.h users depend on g2d-disp-props.h */
#include <g2d-disp-props.h>

#endif

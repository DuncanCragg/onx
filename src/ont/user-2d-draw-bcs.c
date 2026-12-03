
#include "user-2d-internal.h"

static void clamp(int16_t* n, int16_t lo, int16_t hi, bool wrap){
  if(!wrap){
    if(*n < lo) *n = lo;
    if(*n > hi) *n = hi;
  } else {
    if(*n < lo) *n += hi;
    if(*n > hi) *n -= hi;
  }
}

static void bcs_ev(bool down, int16_t dx, int16_t dy, uint16_t control, uint16_t index){
  if(down){
    if(dx){
      if(control == BCS_B && b_swipe_offset != -1){
        b_swipe_offset+=dx; clamp(&b_swipe_offset, 0, bcs_slider_width, false);
        intent.bcs_set_control=BCS_B;
        intent.bcs_set_brightness = (uint8_t)(b_swipe_offset * 255 / bcs_slider_width);
      }
      if(control == BCS_C && c_swipe_offset != -1){
        c_swipe_offset+=dx; clamp(&c_swipe_offset, 0, bcs_slider_width, true);
        intent.bcs_set_control=BCS_C;
        intent.bcs_set_colour = (uint8_t)(c_swipe_offset * 255 / bcs_slider_width);
      }
      if(control == BCS_S && s_swipe_offset != -1){
        s_swipe_offset+=dx; clamp(&s_swipe_offset, 0, bcs_slider_width, false);
        intent.bcs_set_control=BCS_S;
        intent.bcs_set_softness = (uint8_t)(s_swipe_offset * 255 / bcs_slider_width);
      }
    }
    return;
  }
}

#define BCS_LEFT_MARGIN   25
#define BCS_TOP_MARGIN    50
#define BCS_LEFT_PAD       7
#define BCS_TOP_PAD       15
#define BCS_SLIDER_HEIGHT 38
#define BCS_SPACER        10

void draw_bcs(char* path, uint8_t g2d_node) {

  uint8_t brightness = (uint8_t)object_pathpair_int32(user, path, "brightness");
  uint8_t colour     = (uint8_t)object_pathpair_int32(user, path, "colour");
  uint8_t softness   = (uint8_t)object_pathpair_int32(user, path, "softness");

  colours_rgb rgb = colours_bcs_to_rgb((colours_bcs){ brightness, colour, softness });
  if(rgb.r + rgb.g + rgb.b < 20) rgb = (colours_rgb){128,128,128};
  uint16_t c = G2D_RGB256(rgb.r,rgb.g,rgb.b);

  if(g2d_node_height(g2d_node) < G2D_HEIGHT){

    g2d_node_rectangle(g2d_node, 0,0, g2d_node_width(g2d_node),g2d_node_height(g2d_node), c);
    uint8_t s=g2d_node_height(g2d_node) < 60? 2: 3;
    uint8_t m=(g2d_node_height(g2d_node)-8*s)/2;
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "|||");
    return;
  }

  int16_t offx = abs(view_offset_x) < SLIDE_DWELL? 0: view_offset_x;
  int16_t offy = abs(view_offset_y) < SLIDE_DWELL? 0: view_offset_y;

  uint8_t container_g2d_node = g2d_node_create(g2d_node, offx, offy,
                                               g2d_node_width(g2d_node),
                                               g2d_node_height(g2d_node),
                                               view_ev,0,0);
  if(container_g2d_node){

  bcs_slider_width=g2d_node_width(container_g2d_node)-2*BCS_LEFT_MARGIN;

  int16_t b_so = brightness * bcs_slider_width / 255;
  int16_t c_so = colour     * bcs_slider_width / 255;
  int16_t s_so = softness   * bcs_slider_width / 255;

  if(object_pathpair_contains(user, path, "is", "editable")){
    if(b_swipe_offset == -1) b_swipe_offset = b_so;
    if(c_swipe_offset == -1) c_swipe_offset = c_so;
    if(s_swipe_offset == -1) s_swipe_offset = s_so;
  }

  uint8_t y=BCS_TOP_MARGIN;

  // Band showing the colour
  g2d_node_rectangle(container_g2d_node, BCS_LEFT_MARGIN,y, bcs_slider_width,BCS_SLIDER_HEIGHT, c);

  // Brightness
  y+=BCS_SLIDER_HEIGHT+BCS_SPACER;
  uint8_t b_g2d_node = g2d_node_create(container_g2d_node,
                                       BCS_LEFT_MARGIN, y,
                                       bcs_slider_width, BCS_SLIDER_HEIGHT,
                                       bcs_ev,BCS_B,0);
  g2d_node_rectangle(b_g2d_node, 0,0, g2d_node_width(b_g2d_node), BCS_SLIDER_HEIGHT, G2D_GREY_3);
  g2d_node_rectangle(b_g2d_node, 0,0, b_so, BCS_SLIDER_HEIGHT, G2D_BLUE);
  g2d_node_text(b_g2d_node, BCS_LEFT_PAD, BCS_TOP_PAD, G2D_BLACK, 2, "Brightness: %d", brightness);

  // Colour
  y+=BCS_SLIDER_HEIGHT+BCS_SPACER;
  uint8_t c_g2d_node = g2d_node_create(container_g2d_node,
                                       BCS_LEFT_MARGIN, y,
                                       bcs_slider_width, BCS_SLIDER_HEIGHT,
                                       bcs_ev,BCS_C,0);
  g2d_node_rectangle(c_g2d_node, 0,0, g2d_node_width(c_g2d_node), BCS_SLIDER_HEIGHT, G2D_GREY_3);
  g2d_node_rectangle(c_g2d_node, 0,0, c_so, BCS_SLIDER_HEIGHT, G2D_BLUE);
  g2d_node_text(c_g2d_node, BCS_LEFT_PAD, BCS_TOP_PAD, G2D_BLACK, 2, "Colour: %d", colour);

  // Softness
  y+=BCS_SLIDER_HEIGHT+BCS_SPACER;
  uint8_t s_g2d_node = g2d_node_create(container_g2d_node,
                                       BCS_LEFT_MARGIN, y,
                                       bcs_slider_width, BCS_SLIDER_HEIGHT,
                                       bcs_ev,BCS_S,0);
  g2d_node_rectangle(s_g2d_node, 0,0, g2d_node_width(s_g2d_node), BCS_SLIDER_HEIGHT, G2D_GREY_3);
  g2d_node_rectangle(s_g2d_node, 0,0, s_so, BCS_SLIDER_HEIGHT, G2D_BLUE);
  g2d_node_text(s_g2d_node, BCS_LEFT_PAD, BCS_TOP_PAD, G2D_BLACK, 2, "Softness: %d", softness);

  } // if(container_g2d_node)

  if(offx < 0) draw_raw_offset(path, g2d_node, offx);
}


#include "user-2d-internal.h"

static void bcs_ev(bool down, int16_t dx, int16_t dy, uint16_t control, uint16_t index){
  if(down){
    if(dx){
      if(control == BCS_B && g2d_slider_drag(&page.b_slider, dx, false, &page.bcs_set.brightness)){
        page.bcs_set.control=BCS_B;
      }
      if(control == BCS_C && g2d_slider_drag(&page.c_slider, dx, true,  &page.bcs_set.colour)){
        page.bcs_set.control=BCS_C;
      }
      if(control == BCS_S && g2d_slider_drag(&page.s_slider, dx, false, &page.bcs_set.softness)){
        page.bcs_set.control=BCS_S;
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

void draw_bcs(char* path, uint16_t g2d_node) {

  uint8_t brightness = (uint8_t)object_pathpair_int32(user(), path, "brightness");
  uint8_t colour     = (uint8_t)object_pathpair_int32(user(), path, "colour");
  uint8_t softness   = (uint8_t)object_pathpair_int32(user(), path, "softness");

  colours_rgb rgb = colours_bcs_to_rgb((colours_bcs){ brightness, colour, softness });
  if(rgb.r + rgb.g + rgb.b < 20) rgb = (colours_rgb){128,128,128};
  uint16_t c = G2D_RGB256(rgb.r,rgb.g,rgb.b);

  if(is_thumbnail(g2d_node)){

    uint8_t s, m;
    thumbnail_begin(g2d_node, c, &s, &m);
    g2d_node_text(g2d_node, m,m, G2D_BLACK, s, "|||");
    return;
  }

  slidable pg = draw_slidable_begin(path, g2d_node, false);

  uint16_t container_g2d_node = pg.g2d_node;
  if(container_g2d_node){

  uint16_t slider_width=g2d_node_width(container_g2d_node)-2*BCS_LEFT_MARGIN;

  g2d_slider_set_width(&page.b_slider, slider_width);
  g2d_slider_set_width(&page.c_slider, slider_width);
  g2d_slider_set_width(&page.s_slider, slider_width);

  int16_t b_so = g2d_slider_offset_of(&page.b_slider, brightness);
  int16_t c_so = g2d_slider_offset_of(&page.c_slider, colour);
  int16_t s_so = g2d_slider_offset_of(&page.s_slider, softness);

  char* local_owner=object_get_owner(onn_device_object);
  bool can_change=object_path_is_owned_by(user(), path, local_owner) ||
                  object_pathpair_contains(user(), path, "type", "changeable");
  if(can_change){
    g2d_slider_sync(&page.b_slider, brightness);
    g2d_slider_sync(&page.c_slider, colour);
    g2d_slider_sync(&page.s_slider, softness);
  }

  uint8_t y=BCS_TOP_MARGIN;

  // Band showing the colour
  g2d_node_rectangle(container_g2d_node, BCS_LEFT_MARGIN,y, slider_width,BCS_SLIDER_HEIGHT, c, G2D_DEFAULT_CORNER_RADIUS);

  // Brightness
  y+=BCS_SLIDER_HEIGHT+BCS_SPACER;
  uint16_t b_g2d_node = g2d_node_create(container_g2d_node,
                                        BCS_LEFT_MARGIN, y,
                                        slider_width, BCS_SLIDER_HEIGHT,
                                        bcs_ev,BCS_B,0);
  g2d_node_rectangle(b_g2d_node, 0,0, g2d_node_width(b_g2d_node), BCS_SLIDER_HEIGHT, G2D_GREY_3, G2D_DEFAULT_CORNER_RADIUS);
  g2d_node_rectangle(b_g2d_node, 0,0, b_so, BCS_SLIDER_HEIGHT, G2D_BLUE, G2D_DEFAULT_CORNER_RADIUS);
  g2d_node_text(b_g2d_node, BCS_LEFT_PAD, BCS_TOP_PAD, G2D_BLACK, 2, "Brightness: %d", brightness);

  // Colour
  y+=BCS_SLIDER_HEIGHT+BCS_SPACER;
  uint16_t c_g2d_node = g2d_node_create(container_g2d_node,
                                        BCS_LEFT_MARGIN, y,
                                        slider_width, BCS_SLIDER_HEIGHT,
                                        bcs_ev,BCS_C,0);
  g2d_node_rectangle(c_g2d_node, 0,0, g2d_node_width(c_g2d_node), BCS_SLIDER_HEIGHT, G2D_GREY_3, G2D_DEFAULT_CORNER_RADIUS);
  g2d_node_rectangle(c_g2d_node, 0,0, c_so, BCS_SLIDER_HEIGHT, G2D_BLUE, G2D_DEFAULT_CORNER_RADIUS);
  g2d_node_text(c_g2d_node, BCS_LEFT_PAD, BCS_TOP_PAD, G2D_BLACK, 2, "Colour: %d", colour);

  // Softness
  y+=BCS_SLIDER_HEIGHT+BCS_SPACER;
  uint16_t s_g2d_node = g2d_node_create(container_g2d_node,
                                        BCS_LEFT_MARGIN, y,
                                        slider_width, BCS_SLIDER_HEIGHT,
                                        bcs_ev,BCS_S,0);
  g2d_node_rectangle(s_g2d_node, 0,0, g2d_node_width(s_g2d_node), BCS_SLIDER_HEIGHT, G2D_GREY_3, G2D_DEFAULT_CORNER_RADIUS);
  g2d_node_rectangle(s_g2d_node, 0,0, s_so, BCS_SLIDER_HEIGHT, G2D_BLUE, G2D_DEFAULT_CORNER_RADIUS);
  g2d_node_text(s_g2d_node, BCS_LEFT_PAD, BCS_TOP_PAD, G2D_BLACK, 2, "Softness: %d", softness);

  } // if(container_g2d_node)

  draw_slidable_end(path, g2d_node, &pg);
}
